# Keepsake privacy statement

*Keepsake 1.2. Last changed: December 2026.*

Keepsake keeps what you copy on your PC, encrypted. It has no accounts, no ads, no analytics and no tracking. Nothing
you copy is ever sent anywhere by Keepsake.

## What Keepsake keeps, and where

- **What you copy**: text (with its formatting), links, pictures, the names of copied files, and colours. With each
  item, the name of the app it came from and the time you copied it.
- **The text in copied pictures**, so search can find a screenshot by the words in it. Windows reads it on your PC,
  and it's kept encrypted with the picture. Turn this off in **Settings › What is kept › Text in pictures**, and the
  text read so far is forgotten.
- **Your settings.** Keys you give pinned items are kept there by the item's number, never with its text. Your rules
  for what you copy are kept there too, with the app, site, words or pattern each one looks for. Settings aren't
  encrypted, so leave secrets out of your rules.
- **Short crash reports**, if Keepsake ever stops unexpectedly. They say where in Keepsake's code it stopped, with
  Keepsake's and Windows' version numbers. They have nothing you copied in them.

All of this stays in one folder on your PC:

- Installed Keepsake: `%LOCALAPPDATA%\Keepsake`. Only your Windows account can open this folder.
- Portable Keepsake: the `Data` folder next to `Keepsake.exe`.

**Settings › About › Where your history is** shows the folder and opens it.

## How it's protected

- Your history is encrypted on the disk twice, with AES-256 and then ChaCha20.
- Without a password, the key belongs to your Windows account (Windows' Data Protection API). Anyone signed in to your
  account can open your history, but nobody else can, not even with the disk taken out of the PC.
- With a password, the key is made from your password (Argon2id). Keepsake asks for it when it starts, locks again
  after 5 minutes away and when Windows locks, and can let you unlock with Windows Hello. Nobody, including
  Keepsake's maker, can recover a forgotten password.
- What you delete is gone from the disk too: soon after you delete something, Keepsake writes the history anew with a
  new key, so the old places on the disk can't be read again.
- Keepsake's window is hidden from screenshots and screen sharing, so others in a meeting see an empty window.
- What you copy is always shown as text, never as a web page. Pictures or style sheets that copied HTML points to are
  never opened, so copying from a web page can't make Keepsake contact another computer.
- A file opened from outside Keepsake, with a double-click or from a terminal, is imported only after you say so.

Each of these can be changed in **Settings › Privacy and security**.

## What Keepsake leaves out or hides

- **What password managers mark as private.** KeePass, 1Password, Bitwarden and other apps tell Windows not to keep
  what they copy. Keepsake listens and doesn't keep it.
- **Copies from apps you leave out.** Password managers are on this list from the start.
- **Anything copied while Keepsake is paused.**
- **Copies your rules leave out** ("Don't keep it"), or hide.
- **What looks like a password, a key or a card number** is hidden: the list shows only "Hidden" until you choose to
  see it, and it's erased after 15 minutes. Copies from private browser windows are erased after 15 minutes too.
  You can have such items left out entirely instead.

## What goes over the internet

Keepsake connects to the internet for one thing only, and you can turn it off:

- **Looking for new versions.** Once a day, Keepsake downloads a small file from GitHub that says which version is
  the newest. The request has Keepsake's version number in it, and nothing else. GitHub, like every website, sees your
  PC's IP address when it's asked. A new version is downloaded only when you choose to install it, and is installed
  only if it's signed by Keepsake's maker. Turn this off in **Settings › About › Look for new versions**.

Everything else happens on your PC:

- **Copying text from the screen** uses Windows' own text recognition, on your PC. The picture of the screen is
  used only to read the text, and is neither kept nor sent.
- **Picking a colour from the screen** uses a picture of the screen only to show it magnified and read the colour
  you click. Only that colour is kept; the picture is neither kept nor sent.
- **Copying an item as a file** writes it, not encrypted, to a `Keepsake files` folder in your Windows temporary
  folder, so the app you paste into can read it. That folder is emptied when Keepsake quits and when it starts.
- **Reading the text in copied pictures** uses the same text recognition, on your PC. Pictures from private browser
  windows aren't read, and text that looks like a password, a key or a card number isn't kept.
- **Backups** are optional and off until you set them up. They go to a folder you choose. If that folder is in
  OneDrive, Dropbox or a similar service, that service copies the backup to its servers, as it does with your other
  files. Backups are encrypted with a password of their own before they leave Keepsake, so the service can't read
  them.
- **Exports** are written only where you save them. A Keepsake export (`.keepsake`) is locked with a password you
  choose, or with your Windows account, unless you choose to leave it open. JSON and CSV exports are not encrypted:
  anyone who has the file can read it. In a CSV export, text that a spreadsheet would run as a formula (it starts with
  = + - or @) is marked as plain text, so opening the file runs nothing.

## Reporting a problem

**Report a problem** opens a page on GitHub in your browser, with Keepsake's version and Windows' version filled in,
and the crash report if there is one. Nothing is sent until you send it yourself on that page, and you can change or
remove anything first. What you send there is public, and GitHub's privacy statement applies to it.

## Removing your data

- Erase single items, or everything, in Keepsake.
- When you uninstall Keepsake, the uninstaller asks whether to keep your history. If you don't keep it, it's
  overwritten and then deleted.
- Or quit Keepsake and delete the folder `%LOCALAPPDATA%\Keepsake` yourself.

## Questions

Ask on the GitHub page where you downloaded Keepsake.
