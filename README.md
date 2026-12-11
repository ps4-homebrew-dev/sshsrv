# sshsrv

An SSH server for jailbroken PS4 consoles, with a shell and common Unix
tools from an embedded [BusyBox](https://busybox.net). It also runs on Linux.

**Warning:** sshsrv accepts any login, and every copy uses the same host
key. Only run it on a network you trust.

## Download
A prebuilt `sshsrv.self` is attached to each
[release](https://github.com/john-tornblom/sshsrv/releases).

## Building
You'll need the [ps4-homebrew-dev SDK](https://github.com/ps4-homebrew-dev/sdk)
with the libraries from [pacbrew](https://github.com/ps4-homebrew-dev/pacbrew).
```sh
git clone --recurse-submodules https://github.com/john-tornblom/sshsrv.git
cd sshsrv
export PS4_HOMEBREW_SDK=/opt/ps4-homebrew-sdk
make
```

For Linux, install libssh 0.11 or later and run `make -f Makefile.linux`.

## Usage
Send `sshsrv.self` to a payload loader on the PS4, listening on port 9021:
```sh
make test PS4_HOST=<ps4-ip>
```

Then connect with any user name and password:
```sh
ssh <ps4-ip>
```

## License
GPL-3.0-or-later. BusyBox is GPL-2.0-only.
