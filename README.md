# plymouth-patches

Patches for [Plymouth](https://gitlab.freedesktop.org/plymouth/plymouth),
kept as a [pot](https://github.com/Mel34/pot) cookbook recipe for Arch's
`plymouth` package. Written for [rediwm](https://github.com/oxydizer/rediwm)
and its display manager, which hand the screen from the boot splash to the
greeter and on to the desktop without a black frame.

| Patch | What it does | Upstream |
|---|---|---|
| `0001-drm-optional-HDR10-scan-out.patch` | Opt-in HDR10 scan-out in the DRM renderer (`plymouth.hdr`) | not sent yet |
| `0002-kmsg-reader-survive-read-errors.patch` | Fixes a plymouthd abort when `/dev/kmsg` loses records | not sent yet |

Each patch applies on its own. Tested on Arch `plymouth 26.134.222-3`
(kernel 7.3 zen, amdgpu, DP monitor at 2560x1440, HDR10).

## 0001: HDR10 splash

A compositor that runs its output in HDR10 has to switch the signal when it
takes over from the splash. That is a full modeset, and on DP the monitor
goes black for about half a second to a second while it resyncs. With this
patch the splash itself scans out HDR10, so the compositor's first commit
only replaces the buffer (a fastset).

* **Opt-in:** `plymouth.hdr` on the kernel command line. Without it nothing
  changes.
* **Only where it fits:** every connector of the head must have
  `max bpc` reaching 10, `Colorspace` with `BT2020_RGB` and
  `HDR_OUTPUT_METADATA`, and the monitor's EDID must list the SMPTE ST 2084
  EOTF. Never on simpledrm.
* **One atomic modeset**, made once Plymouth holds DRM master: XRGB2101010,
  `max bpc` 10, `Colorspace` BT2020_RGB, an HDR10 static metadata infoframe
  (BT.2020/D65, MaxCLL = MaxFALL = SDR white), and the controller's
  `GAMMA_LUT`, `DEGAMMA_LUT` and `CTM` cleared. If the kernel refuses it, the
  head goes back to Plymouth's usual XRGB8888 legacy path.
* **Colour:** the splash is still drawn in sRGB. Each flushed area is
  converted the way compositors encode SDR content for HDR10: gamma 2.2
  decode, BT.709 to BT.2020, SDR white at `plymouth.hdr-white=<nits>`
  (80–1000, default 203 as in ITU-R BT.2408), then the PQ encode, through
  lookup tables. Set `plymouth.hdr-white` to your compositor's SDR white so
  the hand-over has no brightness step. The result matches rediwm's own
  encode to within one 10-bit code.

Use `plymouth.hdr` only while your desktop runs HDR10. With an SDR desktop
the compositor has to switch back, which costs the same modeset this patch
avoids.

## 0002: kmsg reader crash

When the kernel overwrites `/dev/kmsg` records that Plymouth's kmsg reader
has not read yet (a busy log, `drm.debug` makes it likely), polling the fd
reports `POLLERR` and `read` returns `EPIPE`. `FIONREAD` does not work on
`/dev/kmsg`, so Plymouth's event loop takes the error as a hang-up and frees
the reader's fd watch. The reader had no disconnect handler, so it kept the
freed pointer. When the daemon later detaches from the session
(`plymouth deactivate`, `plymouth quit`), `ply_kmsg_reader_stop` stops that
watch and plymouthd aborts:

```
#4 __assert_fail
#5 ply_event_loop_stop_watching_fd   (libply)
#7 ply_kmsg_reader_stop              (libply-splash-core)
```

Anyone waiting on `plymouth deactivate` gets no answer until the core dump
is written, and the console shows through where the splash was.

The patch adds a disconnect handler that forgets the freed watch, closes the
fd and reopens `/dev/kmsg` 0.1 s later. It also keeps reading after
`EPIPE`, `EAGAIN` and `EINTR`, and starts a new reader with `kmsg_fd = -1`.
`tests/kmsg-reader-flood.c` reproduces the crash: unpatched libraries
segfault (or assert) in `ply_kmsg_reader_stop`; patched, the reader reopens,
receives a later message and stops cleanly.

## Using it with pot

1. Copy `plymouth/` into your cookbook (default `~/Projects/cookbook/`).
   Pointing pot at a checkout of this repository would also list `tests/`
   as a recipe.
2. In pot, prepare `plymouth`, select the patches, cook and install.
3. Plymouth runs from the initramfs: rebuild it (`sudo mkinitcpio -P`, which
   also rebuilds a unified kernel image).
4. For 0001, add `plymouth.hdr` (and `plymouth.hdr-white=` if your SDR white
   is not 203) to the kernel command line. With a unified kernel image that
   is `/etc/kernel/cmdline`, then `mkinitcpio -P` again.

### If prepare fails with `fatal: bad object cea90be…`

Arch's `prepare()` cherry-picks plymouth commit `cea90be` (MR 388), which
pot's shallow fetch of the release tag does not contain. Until pot fetches
such commits itself, add it to pot's cache under a ref, so pot's clone of
that cache picks it up:

```sh
git -C ~/.cache/pot/git/plymouth fetch --depth=2 origin \
  cea90be39d263e388003a07d125b469c0803d55c:refs/tags/pot-keep/cea90be
```

## Checking a boot

With `drm.debug=0x14` on the kernel command line for the test boot:

```sh
journalctl -k -b -o short-monotonic | grep -E 'Atomic commit: (SET|RESET)'
coredumpctl list plymouthd
```

With both patches and an HDR10 desktop, the first command shows one `SET`
for the whole boot, Plymouth's own. The second command shows no new
plymouthd core dumps. `plymouth.debug` writes Plymouth's trace to
`/var/log/plymouth-debug.log`, where 0001 logs `Creating HDR10 buffer` and
`HDR10 modeset on controller N: ok`.

## License

GPL-2.0-or-later, like Plymouth (`COPYING`).
