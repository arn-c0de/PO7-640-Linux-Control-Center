# Security and hardware safety

This project contains privileged code that changes cooling and lighting
hardware. Treat the kernel module, the WMI probe, and every tool that writes to
sysfs, debugfs or I/O ports as security-sensitive.

## Supported versions

Only the current `main` branch is maintained. There is no stable release line
yet, and no hardware other than the PO7-640 is supported.

## Reporting a vulnerability

Report vulnerabilities **privately** to <arn-c0de@protonmail.com>, or through
GitHub's private vulnerability reporting, before publishing any details.
Include the affected commit, prerequisites, impact and a minimal reproduction.

For an immediate safety concern, return all fans to firmware control with
`po7ctl fan all auto`, unload `po7probe` (`sudo rmmod po7probe`), and stop
using the affected build. The firmware takes over fan control within seconds.

The `po7probe` module deliberately exposes low-level WMI calls for research.
Its write path is disabled by default and should only be enabled for as short
a time as necessary. It is not a general-purpose production interface.

## Do not commit or post private machine data

Hardware reports are very welcome, but many diagnostic outputs contain data
that identifies your machine or belongs to the vendor. **Never commit, attach
or paste the following** in pull requests, issues or discussions:

| Do not share | Why |
|---|---|
| Serial numbers, UUIDs, asset tags (`product_serial`, `board_serial`, `chassis_serial`, `product_uuid`) | Identify your machine and are tied to warranty and ownership |
| Full `dmidecode` output, especially `-t system`, `-t baseboard`, `-t chassis` | Contains the serial numbers and UUID above |
| MAC addresses, hostnames, user names, home directory paths | Personal data |
| Firmware or BIOS images, ACPI tables (`acpidump`), BMOF blobs, BIOS settings dumps | Vendor-copyrighted material, and may contain machine-specific data |
| Files or binaries from the vendor's Windows software | Vendor-copyrighted material |
| Passwords, tokens, keys, module signing keys | Credentials |

### What to share instead

The identification a report needs, without serial numbers and without root:

```sh
cat /sys/class/dmi/id/{board_vendor,board_name,bios_version,bios_date}
uname -r
```

Plus, as relevant: `po7ctl status`, the output of
`sudo research/superio/sioid`, and `sudo dmesg | grep -iE 'predator|po7'`.

### Before you commit

- Check what you are about to commit: `git diff --cached` and `git status`.
- Keep captures from research tools (`*-before.*`, `*-after.*`, `idle.txt`,
  `load.txt`, dumps) local. The `.gitignore` covers the usual names, but not
  every file a tool can write.
- If you redact a log, replace the value (for example with `<redacted>`);
  do not just shorten it.

If you have already pushed private data, deleting it in a new commit is not
enough: it stays in the Git history. Contact the maintainer, and treat the
data as public.
