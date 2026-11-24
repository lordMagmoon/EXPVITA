<p align="center">
  <img src="assets/icon-source.png" width="96" alt="VitaDL">
</p>

<h1 align="center">VitaDL</h1>

<p align="center"><b>Send files to your PS Vita by dragging them onto a web page. No FTP, no FileZilla, no cable.</b></p>

---

VitaDL is a PS Vita homebrew app. Open it and the Vita shows an address
(e.g. `http://192.168.0.15/`) and a QR code. Open that address in your
computer's or phone's browser, on the same Wi-Fi:

- **Drag files or folders** onto the page and they're copied to `ux0:`.
- **Browse the memory card**: download, rename, move, copy, delete, create folders, edit text files.
- **Paste links** (`https://...`) and the Vita downloads them by itself to `ux0:/download/`, split across up to 4 connections, with resume.

It's a port of [3dsDL](https://github.com/ankushKun/3dsDL) (Nintendo 3DS) by
ankushKun: the web page, the server and the download engine are 3dsDL's,
adapted to the Vita.

## Installation

1. Download `VitaDL.vpk` from [Releases](https://github.com/lordMagmoon/VitaDL/releases)
   (or from the **Actions** tab → latest build → *VitaDL-vpk*).
2. Copy it to the Vita and install it with VitaShell.
3. Open VitaDL from the LiveArea with Wi-Fi on.

You need a Vita with HENkaku/h-encore (any homebrew-enabled firmware).

## Usage

| On the Vita | In the browser |
|---|---|
| Open VitaDL and leave it open | Open the address shown on screen (or scan the QR code) |
| See each file arrive in the *Activity* list | Drag files into the folder you want |
| START exits | *Send Links* for the Vita to download |

> **Note:** for now, anyone on the same Wi-Fi network can access `ux0:`
> while VitaDL is open, just like VitaShell's FTP. Close it when you're not
> using it. A "Allow this device?" confirmation on the Vita is on the roadmap.

## Building

### VPK (needs [VitaSDK](https://vitasdk.org))

```sh
cmake -B build-vita && cmake --build build-vita
# result: build-vita/VitaDL.vpk
```

Or just push to GitHub: Actions builds the `.vpk` in the official VitaSDK
image. A `v0.1.0`-style tag creates a Release with the `.vpk` attached.

### PC version (for testing without the console)

The same server and download queue, serving an ordinary folder:

```sh
sudo apt install libcurl4-openssl-dev libarchive-dev libzstd-dev
make -f Makefile.host
./build/vitadl_host /tmp/ux0 8080     # open http://127.0.0.1:8080/
tests/smoke.sh                         # automated tests
```

## Layout

| Folder | What it is |
|---|---|
| `source/core`, `source/net` | Portable 3dsDL code: web page, HTTP server, file operations, download engine |
| `source/app` | `Service`: server + download queue + activity list (shared by Vita and PC) |
| `source/vita` | Vita screen (vita2d), network, power |
| `host` | PC version |
| `assets` | Icon, LiveArea, CA certificates (Mozilla) for HTTPS |

## Roadmap

- [x] Web page with drag and drop and a memory-card file manager
- [x] Downloads of links sent from the page, with multiple connections and resume
- [x] Screen with the address, QR code and activity
- [ ] Install `.vpk` straight from the page and from downloads (ScePromoterUtil)
- [ ] Confirm on the Vita before allowing a new device
- [ ] Read a QR code with the rear camera to download a link
- [ ] Type a link on the Vita (IME)
- [ ] Access `uma0:`/`imc0:` and other partitions
- [ ] Translate the page and the app (PT-BR)

## License

GPLv3, the same as 3dsDL. Bundled components keep their licenses:
[QR Code generator](https://www.nayuki.io/page/qr-code-generator-library) (MIT),
[stb_image](https://github.com/nothings/stb) (public domain/MIT),
the [Mozilla CA bundle](https://curl.se/docs/caextract.html) (MPL 2.0).

## Credits

- [3dsDL](https://github.com/ankushKun/3dsDL) by ankushKun: page, server and download engine.
- [VitaSDK](https://vitasdk.org) and [vita2d](https://github.com/xerpi/libvita2d) by xerpi.
