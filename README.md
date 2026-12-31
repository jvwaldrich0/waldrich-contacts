<div align="center">

<img src="data/icon.svg" alt="" width="96">

# Waldrich Contacts

**The people you know, on this computer and in your accounts. For KDE Plasma 6, in dark and light glass.**

![KDE Plasma 6](https://img.shields.io/badge/KDE_Plasma-6-1D99F3?logo=kde&logoColor=white)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52?logo=qt&logoColor=white)
[![GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-green)](LICENSE)

<img src="docs/dark.webp" alt="A list of people with their pictures, and one of them with phones, e-mail and address, in dark glass" width="860">
<img src="docs/light.webp" alt="The next birthdays by month, in light glass" width="860">

</div>

Made to sit next to [Vitro](https://github.com/jvwaldrich0/vitro). It works with any Plasma theme, and follows your colors and accent. The people in the pictures are invented.

- **Find anybody by typing**: a name without its accents, a company, an e-mail, or a phone number in any way to write it.
- **Copy** a number with `Ctrl+C`, or an e-mail with `Ctrl+Shift+C`. *Write* opens your mail program.
- **[Google Contacts](#google-contacts)** in both directions, and **CardDAV**: Nextcloud, Fastmail, iCloud, Radicale and others. It works offline, and sends the changes when the server is back.
- **Repeated contacts** are found, and only merged when you say so. You see the result before, no field is lost, and it can be undone later, also after synchronizing.
- **Birthdays**, by month, also without a year and on February 29. [Waldrich Calendar](https://github.com/jvwaldrich0/waldrich-calendar) shows them too.
- **Pictures, labels, several address books**, and names of any script and order.
- **Import and export** of vCard files, 2.1, 3.0 and 4.0.
- **Undo** for every change, with `Ctrl+Z`.
- **Any width**: a narrow window has everything too.

## No contact gets lost

A small service of your user, `waldrich-contactsd`, keeps the contacts and talks to the servers. The window only shows them.

- A change is confirmed only after it is on the disk.
- **Changed here and on the server?** Nothing is thrown away. You see both versions and choose one, or keep both.
- **Deleted on one side and changed on the other?** The change stays, and you are told.
- **Suddenly most of an address book is missing on the server?** It stays here until you say that it is right.
- **Refused by the server?** The contact stays here with the reason, and you can try again.
- What this app doesn't know about a contact, like the fields of another program, stays in it when you change it.

## Accounts

*+ Account → Account of a server.* The address of the site is enough. If you log in there with two steps, make a password for this app on the site.

- The password goes to the keyring of your desktop (KWallet or GNOME Keyring), never to a file, an export or a backup.
- The certificate of the server is always checked. A connection without encryption is only made after you say so.
- It synchronizes 2 seconds after a change here, when the network is back, and every 15 minutes.
- Some contacts have the address of a picture instead of the picture. That address is only opened when you ask for it, because it tells its owner that you looked.

### Google Contacts

Google only lets in programs that are registered. This one comes without a registration, so it uses yours: a client ID, which is free and takes some minutes, once. The one that you made for Waldrich Calendar works here too.

1. [Make it at Google](https://console.cloud.google.com/auth/overview/personal), of the type **Desktop app**, and download its JSON file.
2. In the same project, enable the [CardDAV API](https://console.cloud.google.com/apis/library/carddav.googleapis.com).
3. Here: *+ Account → Google contacts → Choose the file*. Your browser opens, and you allow it there.

The sign-in and the client ID are only in the keyring; the file isn't needed after that. The app asks for the permission to see and change your contacts, and for nothing else.

- **Asked to sign in again every week?** Google ends the sign-in after 7 days when the project is of the type *External* and still *Testing*. In *Google Auth Platform → Audience*, choose *Publish app*. What you change in the meantime waits, and isn't lost.
- **Taking the account away gives the permission back to Google. That counts for the whole project**: another program that uses the same client ID, like Waldrich Calendar, has to sign in again. The app says so before.
- Google gives each contact back in its own words. What it doesn't keep, like some fields of other programs, stays here.

## Your data

Everything stays in `~/.local/share/waldrich-contacts/`: `contacts.db`, a twin of it, and in `backups/` one copy for each of the last 14 days it was used. If the file ever breaks, the service puts it aside, goes on from the last good copy and tells you.

*Import* takes any `.vcf` file. A contact that is here already isn't added twice, and you can undo all of it. *Export* writes one, of all, of one address book or of the chosen ones.

```sh
systemctl --user status waldrich-contacts    # is it running
journalctl --user -u waldrich-contacts       # what it said
```

### In the search of the desktop

Plasma's search finds the contacts by name, company, phone and e-mail, and so does what else follows the [protocol of Waldrich](https://github.com/jvwaldrich0/waldrich/blob/main/docs/protocol.md). A result opens the contact, copies the number or begins an e-mail. The service answers, at most 5 at a time, and doesn't write down what was looked for. *System Settings → Search → Plasma Search* turns it off.

### Claude and other assistants

`waldrich-contactsd --mcp` is a local [MCP](https://modelcontextprotocol.io) server. It finds and reads contacts and birthdays, and can't change them. For Claude Code:

```sh
claude mcp add --scope user waldrich-contacts -- ~/.local/bin/waldrich-contactsd --mcp
```

It opens no port and needs no key, but what the assistant reads goes to whoever runs it, and these are the data of other people.

## How light

Measured in a virtual screen without a graphics card:

| | 16 contacts | 10,000 contacts |
|---|---|---|
| The service, waiting | 6 MB, doesn't wake up once in 20 seconds | 9 MB, 21 MB right after importing them |
| Start of the window | 0.19 to 0.20 s | 0.21 s |
| The window | 53 MB, 0% when nothing changes | 99 MB, 0% |
| Import the 10,000 | | 1.1 s |
| Search, or save a change | | 2 ms, less than 1 ms |
| Find the repeated ones | | 0.2 s |
| First synchronization with a CardDAV server on the same computer, then one change | | 12 s, 0.15 s |

Memory is PSS, where what is shared with other programs is divided among them. There was no other address book on the computer to compare it with.

## Not here

Calling or texting through the phone (Waldrich Connect has no way to be asked for it), QR codes, CSV files, favorites, groups that are contacts of their own (they are kept, and can't be changed here), accounts of Microsoft or of the desktop (Akonadi, GNOME Online Accounts), LDAP, and reminders of birthdays. KAddressBook, Merkuro and GNOME Contacts have some of these.

## Install

You need Qt 6.9 or later with SQLite, KConfig and KWindowSystem 6, libpsl, libsecret, CMake and a C++20 compiler. On Arch Linux:

```sh
sudo pacman -S --needed base-devel git cmake qt6-declarative qt6-svg qt6-tools kconfig kwindowsystem libpsl libsecret
git clone https://github.com/jvwaldrich0/waldrich-contacts
cd waldrich-contacts
./install.sh
```

It installs for your user only, in `~/.local`, and starts the service without any contact. Without an account it makes no connection. It doesn't become the default app for `.vcf` files, phone numbers or e-mails. `./install.sh --remove` stops it, takes it out and leaves your contacts.

## Keyboard

| Keys | |
|---|---|
| Typing, or `Ctrl+F` | Search |
| Arrows, `Enter` | Go through the list, open |
| `Ctrl+N` | New contact |
| `F2` or `Ctrl+E` | Edit |
| `Ctrl+C`, `Ctrl+Shift+C` | Copy the number, the e-mail |
| `Space`, `Ctrl+A`, or a click with `Ctrl` or `Shift` | Choose several |
| `Ctrl+M` | Merge the chosen ones |
| `Ctrl+D` | Repeated contacts |
| `Delete` | Delete |
| `Ctrl+Z` | Undo |
| `Ctrl+1`, `Ctrl+2` | All, birthdays |
| `Ctrl+I`, `Ctrl+Shift+E` | Import, export |
| `F5` | Synchronize |
| `Ctrl+,` | Preferences |
| `Ctrl+W`, `Ctrl+Q` | Close the window; the service goes on |

## Status

Early, and developed on one machine: Arch Linux, Plasma 6.7, Qt 6.12.

- The tests take vCards of the three versions through reading, changing and writing: folded lines, quoted-printable, old character sets, grouped and unknown fields, labels of their own, pictures, and broken, huge and hostile files. They pass in three locales and four time zones, and with the address and undefined behaviour checks of the compiler.
- Synchronization was tested against a real server (Radicale, with TLS and a real keyring) and against one made to misbehave: slow, failing at any request, with garbage, redirects, a lost history or an empty list.
- Google Contacts was tested **only against an imitation of it**. It follows Google's documentation, which names the permission for CardDAV in its CardDAV guide and not in its list of permissions.
- The service was killed at any moment, and had its files damaged and its disk full.
- Pictures are read by a helper process that can't open files or use the network.
- Tested on X11 and on Wayland (KWin), in virtual screens.
- Found and opened from KRunner on X11 (Xwayland) and Wayland. Its two actions, the number and the e-mail, were tested against stand-ins for Klipper and the portal.
- Not tried: **a real Google account, and the servers of Nextcloud, Fastmail and iCloud**, KWallet with a real login, a real graphics card, a screen reader.

The interface is in English, Portuguese and Spanish; the languages are in `i18n/`. To run the tests: `cmake --build build --target tst_card tst_store tst_sync tst_google tst_window tst_look tst_answers waldrich-contactsd && ctest --test-dir build`. They show nothing and stay on this computer. `tst_answers` is there when KRunner is.

## License

[GPL-3.0-or-later](LICENSE). See [AUTHORS](AUTHORS).
