---
title: Install
description: Put Rackside OS on a device that runs GL.iNet's firmware, with one command over SSH from a computer on the same network.
---

# Install

> **Prizma users** · This guide installs Rackside OS. It does not install Prizma OS or Prizma Stream. [Check RM10 support before you start](../prizma/first-install.md).

Rackside OS installs from the firmware the device comes with. You need the device on GL.iNet's firmware,
connected to a network with internet access, and a computer on the same network with a terminal (macOS,
Linux, or Windows with its built-in `ssh`). It takes about five minutes.

1. Find the device's address: GL.iNet's front screen and its web page show it.
2. On the computer, run (with the device's address in place of `<address>`):

   ```sh
   ssh -t root@<address> 'curl -fsSLo /tmp/install.sh https://rackside-kvm.github.io/install.sh && sh /tmp/install.sh'
   ```

   The password is the one of GL.iNet's web page.
3. The installer checks that it is on a Comet Pro (RM10) with GL.iNet's firmware, finds the newest
   release and checks its signature. Then it tells you what it will change and waits for you to type
   `yes`.
4. It downloads the release (about 45 MB), writes it and restarts the device. Do not unplug it meanwhile.
5. The front screen then shows the code to create the web password ([First start](first-start.md)).

What it changes and what it keeps:

- It writes two things: the system image, as a file on the device's data partition, and Rackside OS's
  `boot` partition (the kernel and the start of the system). It never writes U-Boot, its recovery mode,
  the loader, the partition table or the partition GL.iNet's system lives in.
- Before writing anything it checks the release's post-quantum signature (ML-DSA-65) with the project
  key, which the installer carries, and the SHA-256 of each file. If anything does not match it stops,
  and the device stays on GL.iNet's firmware.
- The settings of GL.iNet's firmware are not carried over: Rackside OS starts as after a factory reset.
- To read the installer before it runs, download it first (`curl -fsSLO https://rackside-kvm.github.io/install.sh`),
  read it, then copy it to the device and run it with `sh`. It is a short shell script.
- After the first start, updates come from Rackside OS itself ([Update](update.md)).

To go back to GL.iNet's firmware, use GL.iNet's own recovery mode with GL.iNet's firmware file
([Recovery](recovery.md)).
