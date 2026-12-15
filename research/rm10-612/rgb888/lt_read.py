
import json
import os
from pathlib import Path
import signal
import stat
import subprocess
import sys
import time

DEVICE = Path("/sys/bus/i2c/devices/1-002b")
VERSION = bytes.fromhex("49 25 03 03 01")
ENV = {"PATH": "/usr/sbin:/usr/bin:/sbin:/bin", "LC_ALL": "C"}


def read(path):
    try:
        return Path(path).read_bytes().strip()
    except FileNotFoundError:
        return b""


def identify():
    if os.geteuid() != 0:
        raise ValueError("Нужен вход по SSH от root.")
    if b"rockchip,rv1126b" not in read("/proc/device-tree/compatible").split(b"\x00"):
        raise ValueError("Не найден RV1126B.")
    stock = b"RK_MODEL=RM10" in read("/etc/version").splitlines()
    rack = b"ID=rackside" in read("/etc/os-release").splitlines()
    if not (stock or rack):
        raise ValueError("Устройство не опознано как GL-RM10 или Rackside.")
    name = read(DEVICE / "name").lower()
    compat = read(DEVICE / "of_node/compatible").replace(b" ", b"").split(b"\x00")
    driver = (DEVICE / "driver").resolve().name.lower()
    if (name not in (b"lt6911", b"lt6911c") or driver not in ("lt6911","lt6911c")
            or not any(x in compat for x in (b"lontium,lt6911", b"lontium,lt6911c"))):
        raise ValueError("На 1-002b не подтверждён LT6911C с ожидаемым драйвером.")
    if not stat.S_ISCHR(os.stat("/dev/i2c-1").st_mode):
        raise ValueError("Нет символьного устройства /dev/i2c-1.")
    tool = next((d + "/i2ctransfer" for d in ENV["PATH"].split(":")
                 if os.access(d + "/i2ctransfer", os.X_OK)), None)
    if not tool:
        raise ValueError("Утилита i2ctransfer отсутствует.")
    version = read(DEVICE / "version").decode("ascii", "replace")
    if version and version != "49.25.3.3.1":
        raise ValueError("Другая версия LT6911C в sysfs: " + version + ". Тест остановлен.")
    return tool, {"os": "Rackside" if rack else "GL.iNet", "name": name.decode(),
                  "version": version or "нет в sysfs", "driver": driver}


def write_pair(first, second):
    return ["w2@0x2b", hex(first), hex(second)]


def gate(enabled):
    return write_pair(0xff, 0x80) + write_pair(0xee, int(enabled))


# Контрольная группа. Из D20C читаются пять байтов версии и D211 (статус).
CONTROL = ((0xA000, 2), (0xD20C, 6), (0xC20C, 2), (0xC206, 2),
           (0xC212, 1), (0xC217, 1))
# Кандидаты XDATA, включая ширину, высоту и два контрольных параметра.
BANK = ((0x0212, 2), (0x021C, 2), (0x0228, 1), (0x022E, 1),
        (0x0237, 1), (0x023A, 1))
# Сопоставление с кодом v3.bin, в том числе с процедурами 0003 и 1F18.
VIDEO = ((0xC202,4), (0xC235,1), (0xA002,1), (0xA050,1),
         (0xA055,1), (0xA057,1), (0xC071,3))
BLOCKS = ((0x0209,24), (0x0226,9), (0x0237,4))


def transfer(tool, fields):
    # -f необходим при привязанном драйвере. Ограничено одним известным адресом.
    # Один комбинированный I2C_RDWR на весь замер, включая закрытие доступа.
    # Это не исключает конфликта с многошаговым доступом драйвера.
    cmd = [tool, "-f", "-y", "1"]
    ops = gate(True)
    previous_bank = None
    for reg, n in fields:
        bank = reg >> 8
        if bank != previous_bank:
            ops += write_pair(0xff, bank)
            previous_bank = bank
        ops += ["w1@0x2b", hex(reg & 255), "r" + str(n)]
    ops += gate(False)
    if sum(x.startswith(("w","r")) for x in ops) > 42:
        raise ValueError("Превышен лимит сообщений I²C.")
    def call(args):
        p = subprocess.run(cmd + args, env=ENV, capture_output=True,
                           stdin=subprocess.DEVNULL, text=True)
        if p.returncode or p.stderr.strip():
            raise OSError(p.stderr.strip() or "Ошибка i2ctransfer")
        return p.stdout.split()
    try:
        data = call(ops)
        if len(data) != sum(n for _, n in fields):
            raise ValueError("Получен неполный ответ.")
        raw = bytes(int(x, 16) for x in data)
    except BaseException as original:
        # Если передача оборвалась до последнего сообщения, делаем одну
        # отдельную попытку закрыть служебный доступ к регистрам.
        try:
            call(gate(False))
        except BaseException as cleanup:
            raise RuntimeError("Не удалось подтвердить закрытие 0x80EE. "
                               "Не повторяйте тест, проверьте видео локально. "
                               + str(cleanup)) from original
        raise
    result = []
    pos = 0
    for _, n in fields:
        result.append(raw[pos:pos+n])
        pos += n
    return result


def controls(items):
    chip, ver, width, height, dtype, mode = items[:6]
    if chip != b"\x16\x05":
        raise ValueError("Код чипа не совпал: " + chip.hex())
    if ver[:5] != VERSION:
        raise ValueError("Версия отличается от 49.25.3.3.1: " + ver[:5].hex())
    if ver[5] != 0x55:
        raise ValueError("Нет стабильного HDMI-сигнала (D211 не равен 55).")
    if dtype != b"\x1e" or mode != b"\x24":
        raise ValueError("Неожиданный профиль MIPI (C212/C217): " +
                         dtype.hex() + "/" + mode.hex())
    w, h = int.from_bytes(width, "big"), int.from_bytes(height, "big")
    if not (640 <= w <= 3840 and 480 <= h <= 2160):
        raise ValueError("Недостоверный размер кадра в контрольных регистрах.")
    return [w, h]


def measure(tool, snapshot=False):
    # Не прерывать комбинированную транзакцию при потере соединения SSH.
    for sig in (signal.SIGHUP, signal.SIGINT, signal.SIGTERM):
        signal.signal(sig, signal.SIG_IGN)
    for proc in Path("/proc").glob("[0-9]*/cmdline"):
        try:
            argv = proc.read_bytes().split(b"\x00")
        except (PermissionError, ProcessLookupError, FileNotFoundError):
            continue
        if any(arg.rsplit(b"/", 1)[-1] in (b"lt6911c_upgrade", b"readreg_lt6911c.sh",
                                           b"i2ctransfer", b"i2cset", b"i2cdump", b"i2cget")
               for arg in argv[:3]):
            raise ValueError("Обнаружена параллельная работа с I²C. Тест отменён.")
    before = transfer(tool, CONTROL + (VIDEO if snapshot else ()))
    size = controls(before)
    time.sleep(0.15)
    second = transfer(tool, CONTROL + BANK + (BLOCKS if snapshot else ()) + ((0xD211,1),))
    if controls(second) != size or second[-1] != b"\x55" or second[:6] != before[:6]:
        raise ValueError("Сигнал менялся во время замера. Результат отброшен.")
    result = {"size": size, "bank": [int.from_bytes(x, "big") for x in second[6:12]]}
    if snapshot:
        result["raw"] = {f"{addr:04X}": data.hex() for (addr, length), data in
                         zip(CONTROL + VIDEO + BLOCKS, before + second[12:-1])}
        time.sleep(0.5)
        result["resolution"] = read(DEVICE / "resolution").decode("ascii", "replace")
    return result


def main():
    tool, meta = identify()
    if sys.argv[1] in ("probe", "snapshot"):
        meta.update(measure(tool, sys.argv[1] == "snapshot"))
    print(json.dumps(meta))


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print("Диагностика остановлена: " + str(exc), file=sys.stderr)
        sys.exit(1)
