# LunoGuard kernel module

LunoGuard is a hardened VPN tunnel kernel module based on WireGuard® and AmneziaWG.

Website: https://www.lunovpn.com · Contact: hi@lunovpn.com

## Table of contents

- [Manual build](#manual-build)
- [Privacy: hidden peer details](#privacy-hidden-peer-details)
- [Configuration](#configuration)
- [Troubleshooting](#troubleshooting)
- [License](#license)

## Manual build

You may need to install kernel headers and/or build essentials packages before running following steps.

1. In Terminal:
    ```shell
    git clone <LunoGuard repo URL> lunoguard-linux-kernel-module
    cd lunoguard-linux-kernel-module/src
    ```

2. Now, if you run modern Linux with kernel version 5.6+, you need to download your kernel's source from anywhere possible
and link resulting tree to `kernel` symlink:
    
    ```shell
    ln -s /path/to/kernel/source kernel
    ```
    
    Please note to find and provide full kernel sourcetree, not only headers. **If you run on legacy kernel (<5.6), you do not need to perform this step.**

3. Now perform build and installation:
    ```shell
    make
    sudo make install
    ```
   
    Or on a capable system you may want to use DKMS for this:
    ```shell
    sudo make dkms-install
    sudo dkms add -m lunoguard -v 1.0.0
    sudo dkms build -m lunoguard -v 1.0.0
    sudo dkms install -m lunoguard -v 1.0.0
    ```

## Privacy: hidden peer details

By default the module never hands a peer's **endpoint**, **latest handshake** time or **transfer**
counters to userspace; it only marks the peer as hidden. With the LunoGuard build of `awg`
(amneziawg-tools), `awg show` prints:

```
peer: QA/I97NxA/nrUtIDt4u+1nd2sxZpH45lFsP6DOMf9Uo=
  preshared key: (hidden)
  endpoint: HIDDEN
  allowed ips: 10.66.49.150/32
  latest handshake: HIDDEN
  transfer: HIDDEN
```

`lg show dump`, `lg show <if> endpoints`, `latest-handshakes` and `transfer` print `HIDDEN`
in those columns. An unpatched `lg` simply omits the three lines. The real values never leave
the kernel, so no userspace tool can recover them.

Controlled by the `hide_peer_info` module parameter (root only):

```shell
cat /sys/module/lunoguard/parameters/hide_peer_info        # 1 = hidden (default)
echo 0 | sudo tee /sys/module/lunoguard/parameters/hide_peer_info   # show temporarily
echo "options lunoguard hide_peer_info=0" | sudo tee /etc/modprobe.d/lunoguard.conf  # persistent
```

For a build where endpoints can never be exposed, compile with `make OMIT_ENDPOINTS=1`.

> Note: with hiding on, `lg-quick save` cannot write peer `Endpoint=` lines back to the config.

The interface link type and netlink family are still named `lunoguard`, so the existing
`lg` / `lgg-quick` tools (amneziawg-tools) work unchanged with `lunoguard.ko`.

## Configuration

> [!IMPORTANT]
> All parameters must be the same between Client and Server, except for Jc, Jmin, and Jmax - these may vary.

- Jc — 1 ≤ Jc ≤ 128; recommended range is from 4 to 12 inclusive
- Jmin — Jmax > Jmin < 1280*; recommended value is 8
- Jmax — Jmin < Jmax ≤ 1280*; recommended value is 80
- S1 — S1 ≤ 1132* (1280* - 148 = 1132); S1 + 56 ≠ S2; recommended range is from 15 to 150 inclusive
- S2 — S2 ≤ 1188* (1280* - 92 = 1188); recommended range is from 15 to 150 inclusive
- H1/H2/H3/H4 — must be unique among each other; recommended range is from 5 to 2147483647 inclusive

`* Assuming a basic internet connection with an MTU value of 1280.`

### What the module enforces

A configuration request is validated as a whole before anything is applied: if any value is
rejected, the interface keeps its previous settings unchanged (no half-applied state). Peer
lists are the exception and are still processed one peer at a time, as in WireGuard. The
hard limits below are looser than the recommendations above:

- Jmin ≤ Jmax. A Jmin of 0 is accepted but treated as 1, so empty datagrams are never sent.
- S1–S4 — padding plus its message must fit in one IPv4 UDP datagram (65507 bytes):
  S1 ≤ 65359, S2 ≤ 65415, S3 ≤ 65443, S4 ≤ 65475.
- H1–H4 — `lo ≤ hi`, and a changed range must not overlap any of the others.
- I1–I5 — at most 65507 bytes in total; negative or unknown tags are rejected.
- Header protection key — when set, S1–S4 must each be at least 12. Sending an
  all-zero key turns header protection off and wipes the key, just like an all-zero
  private key removes the private key.

## Troubleshooting

> [!TIP]
> Please check [Ubuntu Server documentation](https://documentation.ubuntu.com/server/how-to/wireguard-vpn/troubleshooting) for more troubleshooting steps.

### Enable debug logging

To get more details, you can enable the dynamic debug feature for the module:

```shell
echo "module lunoguard +p" | sudo tee /sys/kernel/debug/dynamic_debug/control
```

This will log messages to dmesg, which can be watched live with:
```shell
dmesg -wT
```

### Kernel sourcetree could not be found automatically

In some rare cases, setup script may not find your kernel's sourcetree automatically. You may find appropriate sources by yourself
then and link them to DKMS module sources, e.g.

```shell
ln -s /path/to/your/kernel/sources /usr/src/lunoguard-1.0.0/kernel
```

Reinstall the package thereafter and you should get everything working.

Should you upgrade your kernel in the future, please remember that you may also need refresh sourcetree and update symlinks.

## License

This project is released under the [GPLv2](COPYING).
