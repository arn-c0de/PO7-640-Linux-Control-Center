# Changelog

All notable changes to this project are listed here.

## [0.2.1] – 2026-12-22

### Fixed

- The backup records lighting or fans that only became readable while `po7cc`
  was running — probe or driver loaded after the program started — before the
  first write of that session. It used to wait for the next start and then
  stored what the session had changed as the original state.

## [0.2.0] – 2026-12-22

### Security

- `po7cc` no longer hands its command line to Qt. `-platformpluginpath`,
  `-platform` and `-plugin` made the root process load a library named by the
  caller.
- `XDG_CURRENT_DESKTOP` and `QT_QPA_PLATFORMTHEME` are no longer passed to the
  root process: they could select the GTK 3 theme plugin, which loads modules
  named by the X display's settings. `po7cc` uses Qt's own look instead of the
  desktop theme.
- `po7cc` sets its umask, so `/etc/po7ctl` is never created world-writable.

### Fixed

- The general flags of a saved profile (**Apply these settings at startup**,
  the low-speed opt-in, which halves were recorded) are read back after a
  restart. They were written under a key QSettings does not find again, so
  the restore unit never applied anything. Existing files need no change.
- A fan percentage in the profile that is not a number leaves the channel
  under firmware control instead of being read as 0 %.
- `make install` and `make uninstall` quote `DESTDIR`; a path with a space
  made `rm -rf` act on the part before the space.
- `make check` syntax-checks every script, not only the first of each list.
- The EC tools under `research/superio/` refuse to run while `predator_orion`
  is loaded, since an access in between the driver's index and data write
  would misdirect its PWM value.
- `po7probe`: a failed load removes its debugfs files and buffers.
  `make -C research/probe run` requests the sweep it reports on.
- Percent and PWM are rounded to nearest in both directions. 50 % used to be
  written as PWM 127 and read back as 49 %, in `po7ctl` and in `po7cc`.
- `po7cc --restore` honours **Apply these settings at startup**. The unit used
  to apply the profile whenever the file existed; `--restore --force` applies
  it regardless.
- A profile or backup written while the probe or the driver was not loaded no
  longer switches the lighting off, or resets the fans, when it is restored.
  The half that could not be read is recorded as such, skipped on restore and
  added the first time it can be read.
- `po7cc` finds the hwmon device again after the module was reloaded.
- A lighting change that fails part-way saves and shows the zones it did
  change.
- `predator_orion`: both halves of a tach count are read under one lock and
  re-read when the count rolled over in between; temperatures are treated as
  signed.
- `po7probe`: rebinding a WMI device no longer leaks the result buffer or
  tries to create the debugfs file a second time.
- `po7ctl group rm` removes a name from both the fan and the LED groups
  instead of only the first match; `po7ctl fan` rejects unknown arguments;
  unknown commands are reported without needing the module.
- Module builds in a path with a space stage in `$TMPDIR` when it is set.
- `predator_orion`: writing `1` to `pwmN_enable` on a channel that is already
  in manual mode keeps its setpoint instead of adopting the drifted reading.
- Removing the Debian package or running `make uninstall` disables the
  systemd units instead of leaving dangling symlinks.

### Security

- The launcher no longer runs `pkexec env NAME=VALUE… po7cc`, which made
  `/usr/bin/env` the program polkit authorised and set whatever it was given
  for a root process. It passes `--session-env` arguments instead, and `po7cc`
  accepts only a fixed list of display-related variables with plausible
  values. A polkit action gives the prompt its own text and ties it to the
  installed binary.
- `po7ctl` writes `groups.conf` through a temporary file that is created
  exclusively and renamed into place, and checks every write. Group names are
  limited to `A-Z a-z 0-9 . _ -`; empty, overlong or truncated id lists are
  errors instead of being cut short.
- `po7cc` discards a WMI reply that contains anything but single bytes, limits
  zone names read from the profile, and treats an unreadable profile as
  missing.
- The systemd units run with `NoNewPrivileges`, a read-only file system
  outside `/sys`, no network and no access to home directories.
- `po7ctl` and `po7cc` are built as PIE with full RELRO and stack protector;
  the Makefiles honour `CFLAGS`, `CPPFLAGS` and `LDFLAGS` from the caller.
- The research tools that write to the EC parse their arguments strictly.
- `ecwatch.sh` no longer pastes its interval argument into an awk program,
  which ran arbitrary commands as root; `ledmap.sh`, `ledsweep.sh` and
  `fanhunt.sh` validate their arguments as well.
- CI: actions are pinned to a commit, the checkout token is not persisted,
  the release workflow is read-only apart from the upload job, and jobs have
  a timeout.

### Added

- `make check` runs a hardware-free test of `po7ctl`'s group handling.
- `make check-gui` runs hardware-free tests of the GUI's logic: percent/PWM
  rounding, the LED wire format, profile loading and clamping, the
  captured/not-captured bookkeeping and the session hand-over.

### Changed

- The kernel module uses scope-based locking and therefore needs Linux 6.5 or
  newer to build.
- Internal clean-up without a change in behaviour: Acer's shipped lighting
  profile, the table of fields each effect takes and the stored behaviour of a
  zone each exist once instead of in several copies; the GUI's logic is built
  once and linked into both the program and its tests; `po7ctl` and the
  research scripts share their group, attribute and probe checks.
- The project has one version, the one in `kernel/dkms.conf`: `po7cc` reads it
  from there at build time, and `make check` fails when the Arch recipe says
  something else.
- `po7probe` registers one WMI driver for all six interfaces instead of one
  each. The debugfs files and the module parameters are unchanged.
- DKMS trees now hold a `Kbuild` file instead of the wrapper `Makefile`; the
  two kernel modules share that wrapper (`mk/kmod.mk`).
- `ecmon` and `pwmtest` round duty percentages to nearest, like `po7ctl` and
  the GUI, and `ecmon` also stops cleanly on `SIGHUP`.
- `gui.sh` starts the program through the same launcher as an installed copy.

## [0.1.0] – 2026-11-28

Initial release. Tested on one machine: Predator PO7-640, BIOS R01-B0.

### Added

- `predator_orion` hwmon kernel module for the ITE IT8637E Super I/O: four fan
  channels (PWM 0–100 %), three speed readings, four temperatures, automatic
  and manual mode, works with `sensors` and `fancontrol`.
- DKMS installation, so the module is rebuilt after kernel updates.
- `po7ctl` command-line tool with fan groups and selectors.
- `po7cc` Qt 6 interface: six LED zones (on/off, colour, effects), fan
  setpoints, saved profile with backup and restore.
- systemd units to restore the profile and switch the lighting off at boot.
- Research tools for the Super I/O and the WMI interface.
- Debian package, built and attached to each release, and an Arch `PKGBUILD`.
- Guide for signing the modules with Secure Boot enabled.
- CI that builds both modules, the tools and the GUI on every push.

[0.2.1]: https://github.com/arn-c0de/PO7-640-Linux-Control-Center/releases/tag/v0.2.1
[0.2.0]: https://github.com/arn-c0de/PO7-640-Linux-Control-Center/releases/tag/v0.2.0
[0.1.0]: https://github.com/arn-c0de/PO7-640-Linux-Control-Center/releases/tag/v0.1.0
