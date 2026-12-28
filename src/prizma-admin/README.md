# Prizma Admin panel

[Prizma Daily](../rackside-native/README.md) embeds this panel in its Mac device window. The window is optional. Opening a video session does not require configuring SSH.

The [Mac build](../rackside-native/build.sh) copies the four runtime scripts and the files in [public](public) into the application. The [native bridge](../rackside-native/device_bridge.py) selects a device profile on the Mac. The local HTTP server binds to the loopback interface. Device operations use the owner's SSH configuration. Keep identities, known hosts and device profiles outside the source tree.

## Offline checks

From the repository root, run the panel tests with fake device responses and the profile migration tests with temporary files.

```sh
python3 -IB -m unittest discover -s src/prizma-admin/tests
python3 -IB src/rackside-native/tests/test_device_bridge.py
```

## Source

These files come from the Prizma Web admin component at revision `dccab110e82dc9570d8dd9f25b07c974019b9f24`. This directory contains the panel and its tests. The standalone web viewer and the experimental streaming bridge are separate projects.

Copyright 2026 Prizma Web contributors. See [AGPL-3.0-or-later](../../LICENSES/AGPL-3.0-or-later.txt).
