# CrossInk Carousel · BookFusion Edition

Firmware for the **Xteink X4** based on [CrossInk 2.0.0](https://github.com/uxjulia/CrossInk/releases/tag/v2.0.0). Browse covers in the Flow carousel, download books from BookFusion, and use CrossPoint Sync for reading progress, stats, and clippings.

**Testing branch.** Back up your SD card, including the hidden `/.crosspoint` folder, before trying a build. This port targets the original X4. Hardware testing is still needed. The standard CrossInk installer installs upstream firmware and will replace the custom features.

## Which sync button should I use?

| Goal | Where to go |
| --- | --- |
| Sync the current book with CrossPoint Sync | Reader menu → **Sync Book** |
| Sync multiple books | File Transfer → **Sync Books** |
| Sync one folder | Browse Files → highlight the folder → hold Confirm → **Sync Folder** |
| Browse and download BookFusion titles | File Transfer → **BookFusion** after linking |
| Compare a downloaded EPUB with BookFusion | Reader menu → **BookFusion Sync**, beside **Sync Book** |

The accounts work independently. For example, if you read ahead in the BookFusion app, choose **BookFusion Sync → Apply remote progress** on the X4. Check the page, then use **Sync Book** to share that position with CrossPoint Sync. Each service has its own copy of your progress.

### Set up CrossPoint Sync

1. Open **Settings → System → Sync Server**. The default CrossPoint server is `https://sync.crosspointreader.com`.
2. Enter your username and password. Choose **Sign Up** for a new account or **Authenticate** for an existing one.
3. Use the same account, server, and **Document Matching** setting on all readers.
4. Under **What to Sync**, enable **Reading Stats** and **Clippings** if you want them. Both start off. The **Sync Behavior** setting controls how conflicts are handled.

See [Reading Stats Sync](docs/reading-stats-sync.md) for bulk sync, server compatibility, and privacy settings. A KOReader-compatible server can sync progress. Stats and clippings require a compatible CrossPoint Sync server.

### Link BookFusion

1. Open **Settings → System → BookFusion Sync → Link Account** and connect to Wi-Fi.
2. Scan the QR code or open the displayed address on your phone. Enter the pairing code and approve the request.
3. Open **File Transfer → BookFusion**, choose a title, and wait for the download to finish. Downloads go to the root of the SD card.
4. Open the downloaded EPUB and choose **BookFusion Sync**. Check the local and remote progress before choosing **Apply remote progress** or **Upload local progress**.

On the X4, opening BookFusion from File Transfer briefly restarts the reader in network mode to free memory for the secure connection. Back on the first page returns to Home or the open book. If the library fails to load from Settings, choose **Retry** to try network mode. A certificate error means the reader could not verify the server. Check that your Wi-Fi allows time synchronization.

**Library opens but a download fails?** Select the book again to request a fresh link. If the reader shows an HTTP code, record it. For an SD card error, check that the card is writable and has room for the whole book alongside any existing copy. The reader replaces the old copy only after the transfer finishes.

**Missing the BookFusion Sync action?** Check that your account is linked and you opened the original download. The device looks up the BookFusion ID by file path. Renaming or moving an EPUB breaks that association. A sideloaded copy still has the usual CrossPoint sync options.

BookFusion API requests use the device certificate bundle. Keep SD card backups private because they contain the saved account token.

## Browse by cover

| Feature | How to use it |
| --- | --- |
| Flow carousel | Choose **Settings → Display → UI Theme → Flow**. Under **Carousel Size**, pick 5 covers or 3 larger covers. |
| Home controls | Left and Right move within a row. Up or Down switches between covers and menu icons. Confirm opens the selection. |
| Recent books | In Library settings, set **Recently Opened View** to **Grid**. Choose **Recently Opened** in the Library to see nine covers per page. |
| Books folder | In Browse Files, open `/books` or `/Books` and hold Back for one second to toggle the grid. The first view generates missing EPUB thumbnails. Folders and other file types remain selectable by name. |
| Reading stats | From Flow Home, open Reading Stats for a book with stats. Cycle between recent books and press Confirm to open one. The reader menu keeps CrossInk's detailed stats and date editing. |

Upgrading from 1.4.2? When importing the old fork's `settings.json`, the firmware translates the theme numbers for Flow, RoundedRaff, and Lyra Carousel. An existing `crossink-settings.json` takes priority. If you already tried standard CrossInk, you may need to select Flow again.

## Get the X4 firmware

Check [this fork's releases](https://github.com/tardigradegit/CrossInk-Carousel-Bookfusion/releases) for published versions. A branch build can be newer than the latest release. The updater checks this fork's releases. It does not install branch commits.

To download a test build, open [GitHub Actions](https://github.com/tardigradegit/CrossInk-Carousel-Bookfusion/actions), select a successful **X4 and CrossPoint Sync** run for this branch, and look under **Artifacts** for **CrossInk-X4-BookFusion**. Extract the ZIP before copying the firmware.

To build the testing branch with Git and Python in a fresh virtual environment, run these commands from a short local path. Linux is the environment used for [the branch checks](https://github.com/tardigradegit/CrossInk-Carousel-Bookfusion/actions/workflows/fork-check.yml).

```sh
git clone --recurse-submodules --branch update/crossink-2 https://github.com/tardigradegit/CrossInk-Carousel-Bookfusion.git
cd CrossInk-Carousel-Bookfusion
python -m pip install pioarduino==6.1.19
pio run -e default
```

The X4 build produces `.pio/build/default/firmware-x3-x4.bin`. On a reader with SD updates, copy that file to the card and select **Settings → System → SD Card Firmware Update**. Keep the reader powered on until it finishes. See the [installation guide](docs/installation.md#sd-card-firmware-update) for details. Keep a known working image available for rollback.

## Project and credits

This fork builds on [CrossInk](https://github.com/uxjulia/CrossInk), [CrossInk Carousel](https://github.com/chintanvajariya/CrossInk-Carousel), and [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader). CrossPoint Flow inspired the cover layout. See the [CrossInk user guide](docs/user-guide.md), [data and cache notes](docs/data-cache.md), and [license](LICENSE).
