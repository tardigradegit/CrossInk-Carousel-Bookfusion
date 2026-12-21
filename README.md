# CrossInk Carousel · BookFusion Edition

Firmware for the **Metalio E-INK4 Plus** based on [CrossInk 2.0.0](https://github.com/uxjulia/CrossInk/releases/tag/v2.0.0). Browse covers in the Flow carousel, download books from BookFusion, and use CrossPoint Sync for reading progress, stats, and clippings.

**Testing branch.** Back up your SD card, including the hidden `/.crosspoint` folder, before trying a build. Use this test image only on the Metalio E-INK4 Plus (ESP32-S31). The regular E-INK4 and Xteink readers require different firmware. Hardware testing is still needed. The standard CrossInk installer installs upstream firmware and will replace the custom features.

The Plus uses larger UI fonts. Choose **Settings → Display → UI Scale → Large** for bigger text in supported menus. Book font size remains independent.

## Plus sleep wallpaper

Put PNG or BMP files directly in `/Pictures` on the SD card. Eject the drive and wait for Home before unplugging. Under **Settings → Display → Sleep Screen → Wallpaper**, choose **Custom** for pictures or **Cover + Custom** for a book cover while reading and pictures from Home. Disable **Quick Resume on Timeout** to see wallpaper on idle sleep too.

Pinned images and selected sleep folders take priority. By default the reader tries `/.sleep` or `/sleep`, then `/sleep.bmp` and `/sleep.png`, then `/Pictures`. Use a dedicated sleep folder if you want to limit which images appear.

## Finding the carousel

A quote on Home means the Minimal theme has no recent book. On the Plus in portrait, tap **Settings → Display → UI Theme → Flow** for the carousel. In Minimal you can also swipe down for Settings, up for Menu, or right for Browse (Library if swapped). Opening a book adds it to your recent books. With one recent book, Flow puts the cover beside its title and Read button. Lyra Carousel keeps the cover centered. With more books, Flow uses your three- or five-cover setting. Flow shows labeled shortcuts underneath the carousel in portrait. Tap a side cover to bring it to the center, then tap the center book to read.

## Reading stats and File Transfer

With reading stats enabled, Flow and Lyra Carousel show total time read (hours and minutes), pages turned and books marked finished below the book details in portrait. Tap the panel to open reading stats.

Open **File Transfer → BookFusion** to link your account or browse your linked library. Choose **File Transfer → CrossPoint Sync** for server and account settings, then **File Transfer → Sync Books** for a bulk sync.

## Which sync button should I use?

| Goal | Where to go |
| --- | --- |
| Sync the current book with CrossPoint Sync | Reader menu → **Sync Book** |
| Sync multiple books | File Transfer → **Sync Books** |
| Sync one folder | Browse Files → highlight the folder → hold Confirm → **Sync Folder** |
| Browse and download BookFusion titles | File Transfer → **BookFusion** after linking |
| Compare a downloaded EPUB with BookFusion | Reader menu → bookmark tab → **BookFusion Sync** |

In the BookFusion library, tap **Search** or select it with the buttons. Enter part of a title or author name. The reader checks online library pages in order, skipping pages with no matches. The search screen stays still while the reader checks pages. Large libraries can take time. Back cancels the scan between requests. If results sit untouched for three seconds, the screen refreshes once to clear residual ink. **Load next page** finds the next group of matches. Back on the first results page returns to the original library page. Select Search again to edit or clear the term.

The accounts work independently. For example, if you read ahead in the BookFusion app, choose **BookFusion Sync → Use BookFusion progress** on the Metalio Plus. Check the page, then use **Sync Book** to share that position with CrossPoint Sync. Each service has its own copy of your progress.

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
4. Open the downloaded EPUB, open the reader menu, and tap the bookmark icon. Choose **BookFusion Sync** to compare **This Device** with **BookFusion**.
5. Before switching devices, choose **Send progress to BookFusion** (or **Upload** if there is no previous position). Wait for **Progress uploaded!**. When returning to the Plus, choose **Use BookFusion progress** to move to your cloud position. Use Back to leave both positions unchanged.

Page numbers may differ because devices lay out text differently. Compare percentages before choosing a direction.

### EPUBs already on your SD card

Open the EPUB and choose **Reader menu → bookmark tab → BookFusion Sync**. If the file has no link, choose one of these actions.

- **Link existing book** opens the BookFusion library. Search for the same edition, select it and confirm. This leaves the SD file in place. You can then compare positions.
- **Upload EPUB to BookFusion** asks for confirmation before sending the file, title and author. First enter the [BookFusion Calibre integration key](https://www.bookfusion.com/calibre-api/v1/api-key) for the same account in **Settings → System → BookFusion Sync → Calibre API key**. After upload, tap to select and confirm the new entry in your library. File uploads and reading positions use different identifiers, so check the edition before linking. If an upload is rejected, check for an existing copy before retrying.

### Send progress when closing

Enable **Settings → System → BookFusion Sync → Send progress on close** to check the cloud position when leaving a linked EPUB through Back, Home or the library and browser shortcuts. The reader connects to Wi-Fi and sends a valid position only if the cloud has none or the reader is ahead. Cancel Wi-Fi to leave without sending. This setting defaults to off and does not upload files, move your current page, or run on power loss or sleep. Use **Use BookFusion progress** when resuming from another device.

The reader stores the integration key and sign-in token obfuscated on the SD card. This is not encryption. Keep the card and backups private. Unlinking the account clears both credentials and resets automatic sending.

On the Metalio Plus, opening BookFusion from File Transfer briefly restarts the reader in network mode to free memory for the secure connection. Back on the first page returns to Home or the open book. If the library fails to load from Settings, choose **Retry** to try network mode. A certificate error means the reader could not verify the server. Check that your Wi-Fi allows time synchronization.

**Library opens but a download fails?** Select the book again to request a fresh link. If the reader shows an HTTP code, record it. For an SD card error, check that the card is writable and has room for the whole book alongside any existing copy. The reader replaces the old copy only after the transfer finishes.

**Missing the BookFusion Sync action?** Check that your account is linked and you opened the original download. The device looks up the BookFusion ID by file path. After renaming or moving an EPUB, use **Link existing book** again.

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

## Get the Metalio Plus firmware

Check [this fork's releases](https://github.com/tardigradegit/CrossInk-Carousel-Bookfusion/releases) for published versions. A branch build can be newer than the latest release. The updater checks this fork's releases. It does not install branch commits.

To download a test build, open [GitHub Actions](https://github.com/tardigradegit/CrossInk-Carousel-Bookfusion/actions), select a successful **Metalio Plus and CrossPoint Sync** run for this branch, and look under **Artifacts** for **CrossInk-Metalio-Plus-BookFusion**. Extract the ZIP before copying the firmware.

To build the testing branch with Git and Python in a fresh virtual environment, run these commands from a short local path. Linux is the environment used for [the branch checks](https://github.com/tardigradegit/CrossInk-Carousel-Bookfusion/actions/workflows/fork-check.yml).

```sh
git clone --recurse-submodules --branch update/metalio-plus https://github.com/tardigradegit/CrossInk-Carousel-Bookfusion.git
cd CrossInk-Carousel-Bookfusion
python -m pip install pioarduino==6.2.1 freetype-py==2.5.1 fonttools==4.62.1
pio run -e metalio_eink4_plus
```

The build produces `.pio/build/metalio_eink4_plus/firmware.bin`. This is an application image. Never write it at flash address zero.

- If the reader already runs CrossPoint for the Plus with the matching partition layout and offers an SD firmware update, select this file in the updater. Stop if it rejects the image.
- For a USB install, open [CrossPoint Install](https://crosspointreader.com/install) in desktop Chrome or Edge. Choose **Metalio E-INK4 Plus** and **Custom Firmware**. Check the model before selecting the file. The USB installer may replace the bootloader, partition table, and settings. Keep the original firmware and an SD backup for recovery.
- After installation, press Power and check the screen, touch, page keys, frontlight, sleep and wake before testing Wi-Fi and sync with a spare book.

The S31 platform, EPDiy driver selection, TinyUSB configuration and partition layout follow [CrossPoint's Plus port](https://github.com/crosspoint-reader/crosspoint-reader/pull/4277). The build uses [FreeInk SDK](https://github.com/Free-Ink/freeink-sdk/blob/3b5b9b60ec6ef086498862cbbd8784c8eeda6c80/docs/metalio-eink4-plus-support.md) for the panel and peripherals.


## Project and credits

This fork builds on [CrossInk](https://github.com/uxjulia/CrossInk), [CrossInk Carousel](https://github.com/chintanvajariya/CrossInk-Carousel), and [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader). CrossPoint Flow inspired the cover layout. See the [CrossInk user guide](docs/user-guide.md), [data and cache notes](docs/data-cache.md), and [license](LICENSE).
