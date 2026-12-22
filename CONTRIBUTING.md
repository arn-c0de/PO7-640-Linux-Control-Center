# Contributing

Contributions are welcome, especially reproducible observations from an Acer
Predator Orion 7000 PO7-640. Because this project writes undocumented hardware
registers, safety and traceability matter more than broad hardware guesses.

## Ways to contribute

- **Hardware reports.** Results from another PO7-640, another BIOS release or a
  related Orion desktop help most. Use the *Hardware reports* category in
  Discussions, and start with the read-only tools.
- **Support for another system.** Create a dedicated branch for your machine.
  Keep its hardware identification, mappings and tests separate from the
  confirmed PO7-640 support, and document exactly which machine was used for
  validation. Support must never be enabled for other models only because they
  have a similar name or expose the same WMI GUID.
- **Open questions.** Which LED effect ID shows which animation, and where each
  lighting zone sits on the case. See [ROADMAP.md](ROADMAP.md).
- **UI and documentation.** Layout, styling, usability and wording may be
  improved at any time, as long as hardware-control behaviour and safety checks
  are not changed or weakened.

## Before opening a pull request

1. Keep support restricted to positively identified hardware.
2. Document how a new register or WMI mapping was established.
3. Preserve the firmware fallback for fan control.
4. Never commit firmware dumps, serial numbers or machine-specific captures.
   [SECURITY.md](SECURITY.md) lists what to keep private.
5. Run the hardware-free checks:

   ```sh
   make check
   make
   make gui
   make check-gui
   ```

   Kernel changes must build without warnings against the headers of the
   running kernel. CI builds everything on every pull request.

## Reporting a problem

Include the board model, your kernel version and the complete error message.
Do not paste full DMI, BIOS or system dumps; they describe your machine, not
the bug. For fan issues, include `po7ctl status` before and after the action.
Describe any hardware test precisely, including which channel or LED zone was
changed and how the original state was restored.

## Licence

By contributing you agree that your contribution is licensed under
GPL-2.0-or-later, like the rest of the project.
