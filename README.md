# Keepsake

**Everything you copy, kept and encrypted on your PC.**

Keepsake is a clipboard history for Windows. Press **Win+Alt+V** in any app, find what you copied an hour ago or last
week, and press Enter to paste it where you were. Your history stays on your PC and is encrypted. Nothing you copy is
ever sent anywhere.

![Keepsake's history in the dark theme](docs/history-dark.png)

## Download

**[Download the newest version](../../releases/latest)** for Windows 10 (version 1809 or later) and Windows 11, on
64-bit Intel or AMD PCs.

- **Keepsake-Setup-*version*.exe** installs Keepsake for your Windows account, with no administrator prompt. On its
  first page you can install it for everyone on the PC instead.
- **Keepsake-*version*-portable.zip** runs from any folder, such as a USB drive, and keeps everything in a `Data`
  folder beside it. Portable Keepsake asks for a password, because only the password goes with it from PC to PC.

Keepsake checks for new versions once a day and asks before installing one. You can turn this off in
Settings › About. After an update, a short note says what's new; **Settings › About › What's new** shows all of it,
with buttons to try some of it there and then.

## What it does

- **Keeps text, links, pictures, files and colours**, newest first, with the app each came from and when.
- **Finds anything fast.** Search everything as you type, or filter by kind: text, links, pictures, files, colours,
  pinned. Search forgives typos, and finds screenshots by the words in them.
- **Pastes where you were.** Pick an item and Keepsake pastes it into the app you came from. You can also paste
  without formatting, or always paste plain text into the apps you choose.
- **A quick list at the text cursor.** Win+Alt+C shows your nine newest items right where you type. Press 1 to 9 to
  paste one, Tab for your pinned items, or just type to search everything. Space shows the whole of an item beside
  the list.
- **Copies text from the screen.** Win+Alt+S lets you select part of the screen and keeps its text, even from
  pictures and videos. The text is read on your PC by Windows itself.
- **Says what it kept.** A short "Copied" note appears by the pointer. It never takes the focus or gets in the way of
  your clicks, and it stays out of full-screen games and presentations. You can turn it off in Settings.
- **Changes text for you:** its case, spaces and lines; JSON formatted or on one line; extra indentation taken out;
  URL and Base64 encoding and decoding; sums worked out; units converted between metric and US; long numbers grouped
  in thousands. Formatted text can be copied as Markdown. Each change is kept as a new item, and the original stays as
  it was.
- **Rules for what you copy.** Tag what comes from an app, keep a site's copies as plain text, hide or pin what has
  certain words, or never keep text that matches a pattern. Settings › What is kept › Rules.
- **Fills in forms.** Choose several items, then "Fill in a form": Keepsake pastes them one after another and presses
  Tab between them.
- **Picks a colour from the screen**, kept as a colour item you can copy as HEX, RGB or HSL.
- **Copies as a file.** Paste a picture as a real PNG, or text as a .txt file, wherever a file can go: an upload box,
  a mail, a folder.
- **Names and erasing later.** Give any item a name (Ctrl+R) that search finds. Have an item erased in an hour,
  tomorrow, or once you've pasted it.
- **Pins, tags and snippets** for what you paste again and again, and templates that fill in the date, time or
  clipboard. Give a pinned item a key of its own, and that key pastes it in any app.
- **Keeps secrets secret.** What password managers mark as private is never kept. What looks like a password, a key
  or a card number is hidden until you show it, and erased after 15 minutes.
- **Locks with a password**, if you want one, and locks again after a while away or when Windows locks. Windows Hello
  can unlock it too.
- **Optional backups** to a folder you choose, such as OneDrive or a USB drive. Backups have a password of their own
  and open on any PC.
- **Exports and imports** `.keepsake` files, locked with a password, so you can move your history to another PC.
  It can also export JSON and CSV, and import from them and from plain text.
- **Brings in Windows' own clipboard history** (Win+V), when it's on, with the times things were copied. Its first
  screen offers this, and so does the ⋯ menu.
- **Can open with Win+V** in place of Windows' own clipboard history, if you turn this on in Settings › Keys.
- **Works from a terminal:** `keepsake --paste 3` pastes the third newest item, and `keepsake --help` lists the rest.
- **Looks right everywhere:** Dark, Graphite, Midnight, Light and high contrast, seven accent colours, and any
  display scale.
- **Speaks your language:** English, Español, Deutsch, Français, Português (Brasil), 日本語 and 简体中文.
- **Settings you can search:** type in **Find a setting** (Ctrl+F in Settings) and every setting that fits shows on one
  page, ready to change. It knows other words for them too: "dark mode" finds Theme, "autostart" finds Start with Windows.
- **An icon on the desktop**, if you want one: Settings › General › Icon on the desktop puts it there or takes it away.

| | |
|---|---|
| ![The quick list at the text cursor, with the whole of an item beside it, in the light theme](docs/quick-preview-light.png) | ![Copying text from the screen](docs/screen-text-dark.png) |
| ![Changing text: JSON, encodings and Markdown](docs/change-text-dark.png) | ![Privacy and security settings](docs/settings-privacy-dark.png) |
| ![Rules for what you copy, in Settings](docs/rules-dark.png) | ![Picking a colour from the screen](docs/colour-picker-dark.png) |
| ![The first screen, in the light theme](docs/welcome-light.png) | ![The quick list in high contrast](docs/quick-contrast.png) |

## Keys

| Keys | What they do |
|---|---|
| Win+Alt+V | Open Keepsake |
| Win+Alt+C | The quick list at the text cursor |
| Win+Alt+N | Paste the next item, when you paste items one after another |
| Win+Alt+S | Copy text from the screen |

You can change all of them in Settings › Keys, and give your pinned items keys of their own.

## Privacy

Keepsake keeps your history on your PC, encrypted, and never sends it anywhere. There are no accounts, no ads and no
tracking. **[Read the privacy statement](PRIVACY.md)** for the details.

## Something wrong?

Use **Settings › About › Report a problem**. It opens a new issue here with Keepsake's version already filled in.
Nothing is sent until you send it. If Keepsake ever stops unexpectedly, it tells you the next time it starts and
shows you the short report it kept. The report has nothing you copied in it.

## Translations

The translations other than English are first drafts. If you speak one of these languages and something reads oddly,
please report it. To try your own wording, put a translation file in the `translations` folder of Keepsake's data
folder.

## Uninstalling

Uninstall Keepsake from Windows' Settings › Apps. Your encrypted history is kept, in case you install Keepsake again,
unless you choose to erase it. To erase it later, delete the folder `%LOCALAPPDATA%\Keepsake`.

## Licence

Keepsake is free software under the [GNU General Public License v3.0](LICENSE): you may use, change and share it. It
comes without any warranty.

It comes with Qt 6 (LGPL v3), as DLLs that can be replaced, and the GCC runtime libraries, and is set in EG Tessel, the
EG apps' typeface, under the [SIL Open Font License 1.1](licenses/OFL-1.1.txt). [THIRD-PARTY.txt](THIRD-PARTY.txt) names
them all, with their licences in [licenses](licenses); Keepsake shows them in Settings › About.

## Building

```powershell
.\build.ps1 -Test                  # dist\Keepsake\Keepsake.exe, and the tests
.\build.ps1 -Installer -Portable   # releases\Keepsake-Setup-<version>.exe and the portable zip
```

C++20 and Qt 6.10 with MinGW, from `D:\EGBuildTools` (or the folder `EGBUILDTOOLS` names), where
[Freepad's](https://github.com/Emmanuel-grams/freepad) `setup.ps1` puts them; Inno Setup 6.6 or later for the installer.

A release is made with [tools/release.ps1](tools/release.ps1). It builds a Keepsake that looks for updates in this
repository's releases, signs `update.json` with the release key ([tools/update-key.ps1](tools/update-key.ps1)) and
publishes the release. Keepsake installs an update only when it's signed with that key.

The interface's typeface, EG Tessel, isn't part of this repository. A build takes it from `EGCLIP_FONTS` (by default
`..\EG font family\fonts\EG-Tessel\TTF`) and builds it into the program; without it, Keepsake uses Segoe UI.
