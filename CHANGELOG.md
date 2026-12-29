# Changelog

All notable changes to Area Play. **1.0** is the first public release. Area Play was developed privately under the name *VitaFlow* (versions 1.x to 6.0); that history is summarised below.

## 1.3.1

### Added
- **New Year theme**, offered from 31 December to 3 January (and again every year): city fireworks wallpaper, champagne and party poppers, gold accent.

### Improved
- **Holiday themes keep their own wallpaper** (Christmas, New Year): choosing the theme sets it, leaving the theme puts your wallpaper back. They stay available all year in *Settings ▸ Theme*.

## 1.3

### Added
- **Showcase view** (□ to change the view): the selected game's banner in large with its logo, the covers in a row below, a tint taken from the banner and a slow zoom (both optional). Images come from [SteamGridDB](https://www.steamgriddb.com) with your own free API key (*Settings ▸ Library ▸ SteamGridDB*), downloaded once for the whole library and reduced so they show at once.
- **SteamGridDB images…** in a game's SELECT menu: covers, banners and logos side by side in tabs, plus a *Game* tab when the name was not found.
- **Systems as a carousel:** the console in large with its name and stats, the others faded. **Tile frame** optional.
- **My stats** (left menu): play time, most played games and consoles, milestones, habits, forgotten games, 16 trophies (platinum on the last tier), and a **year in review** in 7 screens, opened by itself from 20 December.
- **Game transfer** between Area Play devices on the same Wi-Fi (*Settings ▸ Network ▸ Game transfer*, or the quick menu): search, both lists side by side, "Already there", Replace / Skip, progress, runs in the background. Retro games, PSP ISO / CSO, and PS Vita games installed on arrival.
- **"Area Play Launcher" bubble created by itself** from an Adrenaline Bubble Manager bubble already on the console (own name, icon and LiveArea). The help window only shows when there is no ABM bubble.
- **Spanish, German, Italian and Portuguese (Brazil)**, picked from the console language. These translations were made with the help of an AI: corrections are welcome in an [issue](../../issues).
- **Delete a game** from its SELECT menu.

### Improved
- One icon for each setting; Veil and Scanner icons redrawn.
- Save status ("Up to date" / "Not up to date") shown at once with the last known state.
- Storage bar shown as a percentage of the memory card.
- A theme can bring its own wallpaper (Christmas): choosing it sets its wallpaper, leaving it puts the previous one back.
- About: SteamGridDB credit.

## 1.2

### Added
- **Saves** (*Settings ▸ Library ▸ Saves*, or *Saves…* in a game's SELECT menu): copies of PSP, PS1 (Adrenaline), PS Vita and RetroArch saves, 3 copies kept per game, restore in one press. Each game shows "Up to date" or "Not up to date". Bulk backup: □ tick, SELECT tick all, △ back up.
- **Automatic save copy** when you come back from a game launched from Area Play (in the background, after start-up).
- **Common save folder** `ux0:data/AreaPlay/sauvegardes`: `Historique/<Maker>/<System>/<game>/<date>` (dated copies) and `Partage/<Maker>/<System>` (latest save of each game, PS Vita included), with Emulation Hub folder names.
- **Newer save on launch:** if `Partage` holds a newer save than the game's own one, Area Play asks: restore and play, keep mine, or cancel.
- **Storage** (*Settings ▸ System ▸ Storage*): space used by games, patches, DLC, saves, VPKs, PSP ISOs and retro games, with deletion (PS Vita games are uninstalled by the system, saves kept).
- **New Christmas theme** (offered from 1 December): Santa's sleigh flies across the moon. The old winter backgrounds are removed.
- **3 new Nexa wallpapers.**
- **"Area Play Launcher" bubble:** PSP ISO / CSO without a bubble are started through a bubble you create once with Adrenaline Bubble Manager. RetroFlow is no longer needed (its bubble is only used if it is the only one). The first time Area Play finds ISOs without this bubble, a window explains the steps (also in *Settings ▸ System ▸ Help*).

### Improved
- Covers: when the libretro thumbnail server does not answer (empty since November 2026), images are taken from the libretro-thumbnails repositories on GitHub. Name search ignores owner prefixes such as "Disney's", "Tom Clancy's", "Sid Meier's".
- Game info (△): favourite and collections next to the system, save status below.
- Every deletion made from *Storage* is written to `ux0:data/AreaPlay/suppressions.txt`.
- Updates can now carry up to 256 files (Area Play Updater 1.1, installed by Area Play).
- Language: on a console that is not set to French, Area Play now starts in English (until you pick a language). Remaining French texts translated.
- Games that have their own Adrenaline bubble are always started through it, with the settings you chose in ABM.

## 1.1

### Added
- **Updates from the app**: Area Play checks for a new version at start-up, shows a small notification and installs it in one press through *Area Play Updater*, which Area Play installs by itself. Every file is checked (size and checksum) before anything is replaced. Automatic installation is optional (Settings > System).
- **What's new** window in Settings > System, with the changes of every version.
- **Wi-Fi transfer**: open the address or scan the QR code shown on the Vita, then send covers, wallpapers, system icons, retro games and PSP ISOs from a PC or a phone. Nothing is deleted: files are only added (a file with the same name, or the game's previous cover, is replaced).
- **Quick menu** (hold START): brightness, volume, Wi-Fi transfer, sleep, back to LiveArea, restart, power off.
- **Back to Area Play after a game** (optional): the small `areaplay_return` plugin is installed by the app after you confirm. It adds one line under `*main` in your taiHEN config.txt and keeps a backup (`config.txt.areaplay.bak`).
- **Built-in secure connection** (curl + OpenSSL): covers and updates work on any firmware, iTLS-Enso is no longer needed.

### Improved
- Connection test (Settings > Network) checks the image server and the update server separately.
- About page: "launcher" wording, new credits (VitaDeploy, curl, OpenSSL).

## 1.0 — first public release (Vita Edition)

### New name and look
- **VitaFlow becomes Area Play.** New bubble ("Area Play Vita Edition"), new faceted "A" logo, new LiveArea banner and smoother LiveArea background.
- **Animated start-up screen**: the edges of the logo light up from the bottom to the top, then the facets fill and the title appears. The loading bar is visible from the start.
- **Settings > Appearance > Start-up wallpaper**: show the LiveArea artwork behind the start-up animation (Yes) or keep your wallpaper (No).
- Settings, collections and covers of VitaFlow are taken over automatically on first start (`ux0:data/VitaFlow` → `ux0:data/AreaPlay`). Area Play installs next to VitaFlow (new Title ID `ARPL00001`).

### Added
- **Catalogue view**: carousel with an information band, Down opens the grid with a short animation.
- **Christmas theme** (offered from 1 December to 6 January): winter backgrounds, falling snow, garland, holly, tree / gift / snowflake icons, gentle celesta sounds.
- **Settings > Network**: connection state, IP address, connection test; Wi-Fi bars show the real signal (touch them to open the Network page).
- **About page**: version, credits, licences, transparency note.
- **Battery**: orange at 20 %, red at 10 %, lightning bolt while charging.
- **PSP ISO / CSO without a bubble** launched through the RetroFlow Adrenaline Launcher bubble when it and AdrBubbleBooter are installed (optional).
- **English interface**, switchable at any time (Settings > Display > Language). More languages can be added with a simple text file, without recompiling.
- **New search screen**: on-screen keyboard on the left, results with cover and system on the right, updated at every letter.
- **Rename a game** (SELECT > Rename...). Covers are then searched with the new name.
- **Cover region** (Europe, France, USA or Japan first) and **other cover version** (choose among every matching cover on the server).
- **Remove a system**: START on its tile.
- Battery percentage, version in the bottom-right corner, optional FPS counter.

### Improved
- Navigation sounds without crackling.
- Left menu: full names (Collections, Homebrews), cleaner glossy reflections, Launch button with its shadow and glow.
- Game sheet: cover lower, hints on the right, a single "Close" hint.
- Covers found even with typos, roman numerals (II = 2), missing subtitles or dash-separated file names.
- Keyboard: Square deletes, Triangle adds a space, SELECT clears all; the right stick moves the cursor.
- Emu4Vita++ cores always listed, even with a very large number of RetroArch cores.

## VitaFlow 5.x — retro systems and emulators (private)

- **5.9** New keyboard (AZERTY page + numbers / punctuation / accents), cover region, other cover version, better title matching.
- **5.8** Covers found despite small typos in file names.
- **5.7** Standalone emulators detected and offered as cores: DaedalusX64 (N64), Flycast (Dreamcast), DSVita (DS), Azahar (3DS), EasyRPG. `ux0:roms` folder created with a README.
- **5.6** Visible covers are loaded before background preloading.
- **5.5** Disk cache for decoded covers (instant reload), twice as many covers kept in memory.
- **5.4** PS1 games recognised (bubble ID, disc ID, EBOOT category) and grouped in a PS1 system; PS1 EBOOTs without a bubble launched through RetroArch; **Emu4Vita++** support; START no longer quits.
- **5.3** System order (Square on a tile), dedicated image folders, replaceable icons folder, 26 accent colours, full-screen game backgrounds.
- **5.2** Choose a game's cover and background from your own images.
- **5.1** Large system images accepted, image picker across folders, cores filtered per system, 4 parallel downloads.
- **5.0** **Retro games through RetroArch**: ROMs listed per system, launched directly with the chosen core, covers from libretro-thumbnails.

## VitaFlow 4.x — interface and performance (private)

- **4.9** PSP and PS1 games launched through their LiveArea bubbles.
- **4.8** Search box in the top bar, large touch keyboard.
- **4.7** Search, navigation sounds (replaceable WAV files), Japanese titles, replaceable icons.
- **4.6** Smooth start-up screen, menu fades in already complete.
- **4.5 / 4.4** Stable display: start-up preloading, fade-in for late images, GPU-friendly backgrounds.
- **4.3** Large libraries (up to 2,000 apps), images kept in memory only near the selection.
- **4.1 / 4.2** Background image loading, memory fixes, FPS counter, anti-aliasing option.
- **4.0** **Wallpapers** (8 included + your own), **Collections**, rounded vector interface, glass menus.

## VitaFlow 1.x – 3.x — foundations (private)

- Native launcher (VitaSDK + vita2d) for PS Vita games, PSP bubbles and homebrews.
- Carousel, grid and list views, per menu.
- Favourites, sorting, custom systems, hidden games, game details (launch count, play time).
- Touch screen support.
- Automatic cover download (hexflow-covers, same source as RetroFlow).
- LiveArea bubble.
