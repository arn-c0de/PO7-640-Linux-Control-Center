# Changelog

All notable changes to this project are listed here.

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

[0.1.0]: https://github.com/arn-c0de/PO7-640-Linux-Control-Center/releases/tag/v0.1.0
