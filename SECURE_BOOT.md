# Using the modules with Secure Boot

With Secure Boot enabled, the kernel only loads modules signed with a key it
trusts. An unsigned `predator_orion` or `po7probe` fails with:

```
modprobe: ERROR: could not insert 'predator_orion': Key was rejected by service
```

You do not need to turn Secure Boot off. Sign the modules with your own key
and enrol that key once in the firmware through the MOK manager (Machine Owner
Key). After that, DKMS signs every rebuild on its own.

Check whether Secure Boot is on:

```sh
mokutil --sb-state
```

## Ubuntu, Linux Mint, Debian (DKMS)

DKMS signs the modules it builds with a local key. Find out where it is:

| Distribution | Public key | Private key |
|---|---|---|
| Ubuntu, Linux Mint | `/var/lib/shim-signed/mok/MOK.der` | `/var/lib/shim-signed/mok/MOK.priv` |
| Debian, DKMS 3.x | `/var/lib/dkms/mok.pub` | `/var/lib/dkms/mok.key` |

On Ubuntu and Mint, if the key does not exist yet, create it:

```sh
sudo update-secureboot-policy --new-key
```

On Debian, DKMS creates its key the first time it builds a module.

**1. Check whether the key is already enrolled.** Many systems enrolled it
when another DKMS module (for example a graphics driver) was installed:

```sh
sudo mokutil --test-key /var/lib/shim-signed/mok/MOK.der   # Debian: /var/lib/dkms/mok.pub
```

If it says the key is already enrolled, skip to step 3.

**2. Enrol it.** Choose a one-time password when asked; you need it once,
right after the reboot:

```sh
sudo mokutil --import /var/lib/shim-signed/mok/MOK.der    # Debian: /var/lib/dkms/mok.pub
sudo reboot
```

A blue *MOK management* screen appears before the system starts. Choose
**Enroll MOK → Continue → Yes**, enter the password, then **Reboot**. If you
miss the screen, run `mokutil --import` again.

**3. Rebuild and load the modules** so they are signed with the enrolled key:

```sh
sudo make install                                # or reinstall the package
sudo modprobe predator_orion
```

For the LED probe, the same applies: `sudo make -C research/probe install-rw`.

## Other distributions (Fedora, Arch, …)

Create a key pair once and keep the private key safe:

```sh
sudo mkdir -p /root/mok && cd /root/mok
sudo openssl req -new -x509 -newkey rsa:2048 -nodes -days 36500 \
  -subj "/CN=Local module signing key/" -outform DER \
  -keyout MOK.priv -out MOK.der
sudo chmod 600 MOK.priv
sudo mokutil --import MOK.der    # then reboot and enrol, as in step 2 above
```

Tell DKMS to use it, in `/etc/dkms/framework.conf`:

```sh
mok_signing_key="/root/mok/MOK.priv"
mok_certificate="/root/mok/MOK.der"
```

Then reinstall the modules as in step 3.

## Without DKMS (`make install-static`)

A module built by hand has to be signed by hand, after every build:

```sh
sudo /usr/src/linux-headers-$(uname -r)/scripts/sign-file sha256 \
  /var/lib/shim-signed/mok/MOK.priv /var/lib/shim-signed/mok/MOK.der \
  kernel/predator_orion.ko
```

The path of `sign-file` differs between distributions; it is under
`/lib/modules/$(uname -r)/build/scripts/` on most of them.

## Checking the result

```sh
modinfo -F signer predator_orion    # shows the name of your key
sudo dmesg | grep -i -E 'predator|po7|signature'
```

Keep the private key private. Anyone who has it can sign modules your
machine will load. Never commit it or attach it to an issue.
