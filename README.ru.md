<p align="center">
  <img src="docs/prizma/images/prizma.png" width="92" alt="">
</p>
<h1 align="center">Prizma</h1>
<p align="center">
  <strong>Клиенты KVM для Mac, iPhone и iPad</strong><br>
  Смотрите HDMI-видео с компьютера через GL.iNet Comet Pro (GL-RM10) и управляйте им по локальной сети.<br>
  <a href="docs/prizma/first-install.ru.md"><strong>Новая RM10?</strong> С чего начать</a> · Публичного установщика Prizma OS пока нет.
</p>
<p align="center">
  <a href="https://github.com/dreamw0rk/Rackside-RM10/releases/download/prizma-0.41/Prizma-Daily-0.41.zip"><strong>Скачать для Mac</strong></a> &nbsp; · &nbsp;
  <a href="https://github.com/dreamw0rk/Rackside-RM10/releases/download/prizma-0.41/Prizma-Mobile-0.7.0-Xcode.zip"><strong>Проект Xcode для iOS</strong></a> &nbsp; · &nbsp;
  <a href="https://github.com/dreamw0rk/Rackside-RM10/releases/tag/prizma-0.41">О выпуске</a> &nbsp; · &nbsp;
  <a href="README.md">English</a>
</p>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/prizma/images/prizma-dark.webp">
  <img width="100%" src="docs/prizma/images/prizma-light.webp" alt="Подключения на Mac и параметры той же RM10 на iPhone">
</picture>

<p align="center">
  <sub>Экраны AppKit и UIKit с тестовыми адресами · <a href="docs/prizma/images/prizma-light.webp">Светлая тема</a> / <a href="docs/prizma/images/prizma-dark.webp">Тёмная тема</a></sub>
</p>

## Что понадобится

На [подготовленной GL-RM10](docs/prizma/first-install.ru.md) должен работать совместимый сервер Moonlight с приложением **RM10 HDMI** и возможностью сопряжения. Подключите компьютер к плате через HDMI для видео и через USB для управления. Для первого запуска Mac или телефон должны видеть адрес RM10 в локальной сети.

| Клиент | Требования | Установка |
| :--- | :--- | :--- |
| [Prizma Daily 0.41 · сборка 46](src/rackside-native/README.md) | Mac с Apple Silicon, macOS 27 и новее | Распакуйте ZIP и перенесите приложение в «Программы». Подпись локальная, без нотариального заверения Apple |
| [Prizma Mobile 0.7.0 · сборка 14](src/prizma-ios/README.md) | iOS или iPadOS 17 и новее, аппаратный HEVC | Откройте `src/prizma-ios/Prizma.xcodeproj` в распакованном проекте. Укажите свою команду в Signing & Capabilities и выберите устройство |

В обоих архивах только клиенты. Установщик Rackside OS не устанавливает Prizma OS и Prizma Stream. Если macOS блокирует открытие ZIP-сборки, можно [собрать приложение на своём Mac](src/rackside-native/README.md#build).

[Контрольные суммы SHA-256](https://github.com/dreamw0rk/Rackside-RM10/releases/download/prizma-0.41/SHA256SUMS) · [Как проверить файлы](docs/prizma/README.md#verify-the-download) · [Результаты тестов](docs/prizma/checks.md)

## Первое подключение

1. **Добавьте компьютер.** Нажмите **+** или **⌘N** на Mac. Укажите локальный IPv4-адрес RM10 и удобное имя.
2. **Создайте пару.** Нажмите **Подключиться**, затем **Продолжить**. За 45 секунд введите четырёхзначный PIN на экране RM10 или в разделе **Доступ** на панели платы. Для Mac и телефона нужны отдельные сопряжения.
3. **Проверьте картинку.** Для начала выберите 60 кадров/с. На Mac включите **Только просмотр** до начала сеанса. На iPhone и iPad сеанс сразу открывается в режиме просмотра. Когда понадобится управление, нажмите **Включить ввод**.

Для уже сопряжённой платы кнопка **Проверить** проверяет доступность без запуска видео. Монитор на карточке нарисован локально. Изображение с удалённого компьютера появляется только в сеансе.

## В повседневной работе

**На Mac** закрепите частые подключения в избранном, выберите профиль для дома, VPN или внешнего дисплея. **⌘F** открывает поиск, **⌘P** показывает команды, **⌘D** завершает сеанс. В [параметрах видео](docs/prizma/images/options.webp) можно включить догоняющий режим после пауз. «Быстрая мышь» переносит стрелку, только когда удаётся определить её форму и скрыть прежнее положение.

**На iPhone и iPad** [карточка избранного](docs/prizma/images/mobile-dark.webp) открывает сеанс одним касанием. Доступны режимы «Трекпад» и «Касание», увеличение до 6× и экранная клавиатура. При выводе видео на совместимый внешний монитор телефон или планшет можно использовать как трекпад. [Жесты и настройка](src/prizma-ios/README.md#работа-с-телефона).

**Для видео** Prizma использует HEVC, VideoToolbox и Metal. Для 120 кадров/с нужны сигнал 1080p120, совместимый режим захвата и дисплей с подходящей частотой. Если сервер поддерживает уточнение цвета 4:2:2, его можно включить для мелкого цветного текста.

### Доступ агента через MCP на Mac

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/prizma/images/mcp-dark.webp">
  <img align="right" width="320" src="docs/prizma/images/mcp-light.webp" alt="Настройки MCP с выключенным доступом">
</picture>

По умолчанию доступ **выключен**. В **Prizma → Настройки → MCP** можно скопировать команду для Codex или Claude Code. Приложение не выполняет её автоматически.

В открытом сеансе сверьте код, имя компьютера и запрошенные права. Для просмотра и управления нужны отдельные подтверждения. Агент получает весь кадр HDMI, включая окна поверх Citrix. Клиент может отправить кадр своему провайдеру.

Разрешение действует пять минут. При смене приложения действия приостанавливаются. Нажмите **Esc** в Prizma или кнопку **Стоп**, чтобы отозвать доступ.

[Настройка, проверка и отключение MCP](src/rackside-native/agent/README.md)

<br clear="all">

## Как устроен проект

Это форк [Rackside OS](https://github.com/Rackside-KVM/Rackside-RM10). В [описании Rackside](RACKSIDE.md) сохранены инструкции по установке и восстановлению ОС. Эксперименты с передачей видео на RM10 описаны [отдельно](research/rm10-612/SLOT.md). Стандартная прошивка GL.iNet сама по себе не предоставляет нужный сервис Prizma.

[Код Mac](src/rackside-native) · [Код iOS](src/prizma-ios) · [Панель управления](src/prizma-admin) · [Ранний прототип сервера](src/moonlight) · [Испытания RM10](RM10.md)

Клиенты распространяются под GPL-3.0-or-later, панель Prizma Admin и её мост на Python — под AGPL-3.0-or-later. Для остальных компонентов действуют [собственные лицензии](LICENSE.md).
