# Changes

## 0.5.3 (2026-12-22)

**Changed**

- **HarissaDC's own Xbox 360 achievements** are off unless you turn them on (Settings > Achievements > Xbox 360 achievements). This also applies when you update from an older version. Achievements already in your profile stay there.

**Fixed**

- **Alone in the Dark: The New Nightmare**: "New Game" was greyed out in the main menu when no Dreamcast BIOS files were used. The built-in BIOS now lets the game recognise its first disc. The fix applies to every region; it was tested with the USA version.
- **Save states**: when a save state cannot be written (disk full...), the state already in the slot is kept instead of being lost, and the message gives the error and the free space.
- **Sonic Adventure (USA) with the "Widescreen 16:9" patch in its disc image**: HarissaDC recognises the patch, leaves its own 16:9 patch off and shows the whole picture (Settings > Graphics > Aspect ratio: 16:9).

**Known issues**

- Arcade games that need a network server (Dragon Treasure 3...) stop and wait for it; the trackball games (Bass Fishing Challenge, Wai Wai Drive) have no trackball yet.
- The Atomiswave versions of the wheel and light gun games (Maximum Speed, Faster Than Speed, Sports Shooting USA, Ranger Mission...) are not checked on a console yet.
- Looney Tunes: Space Race's races, Unreal Tournament, Dragon Riders and Test Drive Le Mans stay below 60 fps in their heaviest scenes.

## 0.5.2 (2026-12-19)

**New**

- **The Dreamcast microphone**: games made for it (Seaman, Alien Front Online, Planet Ring) get a microphone in slot B of controller 1 (in place of its vibration pack), from an Xbox 360 headset plugged into a controller, a USB microphone plugged into the console (karaoke microphones, many PC USB headsets) or a Kinect. Settings > Advanced > Microphone: Auto (the default: headset, then USB, then Kinect, in the games made for it), Off, or one source for any game. The sound only goes to the game. Tested with a Kinect and a USB headset; the Xbox 360 headset is untested (no headset here).
- **The memory card's screen on the TV**: the little screen of each controller's memory card (VMU) can be shown in the side bars of the 4:3 picture, players 1-2 at the top, 3-4 at the bottom (Settings > Interface > Memory card screen, off by default). Save states keep it.
- **Eight save state slots per game** instead of four (pause menu and the in-game slot shortcut). Your states in slots 1-4 are kept.
- **Consoles set to a 4:3 display**: the picture now fills the screen instead of sitting between black bands. `display=auto|4:3|16:9` in harissadc.ini overrides the console's setting.
- **Emulated CPU speed** (Settings > Advanced): Auto, or 100% down to 30%. It replaces "Fewer frames when slow". Auto, the default, slows the Dreamcast's CPU only when a game known to gain from it falls behind. For another slow game, try 90%, 80%...: some run faster, others play in slow motion. It can be changed while playing and saved per game.

**Faster**

- **Sakura Taisen 4**: its battles at 54-60 fps (39-53 before).
- **Garou / Fatal Fury: Mark of the Wolves**: about 59 fps on average in its intro and its fights; the heaviest scene of the intro runs at about 40.

**Fixed**

- **Garou / Fatal Fury: Mark of the Wolves**: no longer stays minutes on the SNK logo.
- **Garou / Fatal Fury: Mark of the Wolves** (Japan and USA): the shadows under the players no longer blink; they are see-through and always there.
- **Street Fighter III: Double Impact** and other games drawing 240-line pictures: shown 4:3 at full height instead of squashed across the screen.
- **Games that ask for the Dreamcast's menu** (Seaman when you answer "No" to a new habitat): back to the game list instead of a frozen screen.

**Known issues**

- Arcade games that need a network server (Dragon Treasure 3...) stop and wait for it; the trackball games (Bass Fishing Challenge, Wai Wai Drive) have no trackball yet.
- The Atomiswave versions of the wheel and light gun games (Maximum Speed, Faster Than Speed, Sports Shooting USA, Ranger Mission...) are not checked on a console yet.
- Looney Tunes: Space Race's races, Unreal Tournament, Dragon Riders and Test Drive Le Mans stay below 60 fps in their heaviest scenes.

## 0.5.1 (2026-12-11)

**New**

- **Memory cards in save states**: a save state now keeps the game's memory card, and loading it puts that card back (the card that was there is kept beside it as `.bak`). A game that remembers where its file is on the card (Sonic Shuffle...) no longer stops on "No VMU found" after a state is loaded. Save states made with 0.5.1 do not load in 0.5.0; older states still load.
- **Old saves come back**: the first time a game gets its own memory card, it takes that game's files from the card every game shared before 0.3.0 (`saves\vmu_a1.bin`).
- **The NAOMI / Atomiswave set list is built into the emulator**: updating with the built-in updater is enough for the arcade games, no need to copy the `naomi` folder by hand any more (HarissaDC writes `naomi\naomi.dat` itself when it is missing or out of date).

**Faster**

- **Test Drive Le Mans**: races at about 55 fps (about 45 before).

**Fixed**

- **Sonic Shuffle**: stuck on "No VMU found. Please insert a VMU" after loading a save state (with states made from 0.5.1 on: a state made with an older version still lacks its card).

**Known issues**

- Arcade games that need a network server (Dragon Treasure 3...) stop and wait for it; the trackball games (Bass Fishing Challenge, Wai Wai Drive) have no trackball yet.
- The Atomiswave versions of the wheel and light gun games (Maximum Speed, Faster Than Speed, Sports Shooting USA, Ranger Mission...) are not checked on a console yet.
- Looney Tunes: Space Race's races, Unreal Tournament, Dragon Riders and Test Drive Le Mans stay below 60 fps in their heaviest scenes.

## 0.5.0 (2026-12-10)

**New**

- **NAOMI arcade games**. Put the game's ROM set zip in the `games` folder, named as MAME names it (for example `slasho.zip`); a clone needs its parent's zip beside it. Encrypted cartridges are supported. Decrypted dumps (a `.bin` or `.dat`, with or without its `.lst`, in a zip or 7z) work too. GD-ROM games: the set's zip plus its disc (`.chd`, `.gdi` or `.cue`) beside it or in a folder named after the set. On the first start the game's cartridge is built into `cache\naomi` (about 40 seconds for Slash Out; large games take several hundred MB there).
- **Atomiswave arcade games**: the 34 Atomiswave ROM sets (for example `kofxi.zip` for The King of Fighters XI), in the `games` folder.
- **No arcade BIOS needed**: HarissaDC has its own for both. Sega's NAOMI BIOS (`naomi.zip`) and Sammy's Atomiswave BIOS (`awbios.zip`) are optional, in the `bios` folder; save states work with or without them.
- **Arcade controls**: L3 inserts a coin, R3 is Service, BACK + R3 is Test (the arcade settings menu); the emulator menu has the same three. Each game gets its own layout: wheels and pedals on the left stick and the triggers (Crazy Taxi, 18 Wheeler, Maximum Speed...), six-button fighting games (X Y RB / A B RT), light guns (aim with the left stick, A or RT fires, B fires off the screen).
- **Free play** by default; add `freeplay=0` to `harissadc.ini` to play with coins (the game's previous coin setting comes back).
- Arcade games get their box art (NAOMI and Atomiswave pictures), their 16:9 patches when there is one, and vertical games are turned with **Orientation: Auto**.

**Faster**

- **Shenmue**: 60 fps with V-Sync on (about 47 before).
- **Virtua Tennis 2 (Europe)**: matches at 56-60 fps (40-45 before).

**Fixed**

- **Evil Twin**: a strip of the scene showed above the black bar at the top of the screen.
- **DX Game of Life - Jinsei** (self-boot CDI): black screen with the built-in BIOS.
- **Ikaruga**: after "Now Loading" the screen stayed black with only the game's logo. With the built-in BIOS, the text games write with the console's own font (here "save file created, press Start") was invisible; the built-in BIOS now has a system font.
- **NeoGeo Battle Coliseum** (Atomiswave): the screen stayed black after pressing Start on the title screen; the player select screen, the versus screen and the fights now follow.
- **Rayman 2**: a grid of bright lines on the ground (since 0.4.1).

**Known issues**

- Arcade games that need a network server (Dragon Treasure 3...) stop and wait for it; the trackball games (Bass Fishing Challenge, Wai Wai Drive) have no trackball yet.
- The Atomiswave versions of the wheel and light gun games (Maximum Speed, Faster Than Speed, Sports Shooting USA, Ranger Mission...) are not checked on a console yet.
- Looney Tunes: Space Race's races, Unreal Tournament and Dragon Riders stay below 60 fps in their heaviest scenes.

## 0.4.1 (2026-12-03)

**New**

- **Dreamcast keyboard** (#53): a USB keyboard or a chatpad on the Xbox works as the Dreamcast keyboard. **The Typing of the Dead** gets it by itself. A French AZERTY keyboard types the letters printed on its keys (**Settings > Controls > Keyboard layout**: Auto, QWERTY or AZERTY; Auto picks AZERTY when the console is in French).

**Faster**

- **Dead or Alive 2**: fights at about 57 fps (about 40 before).
- **Ecco the Dolphin: Defender of the Future**: 59-60 fps in play and in the intro (51 and 38-50 before) (#62).
- **Looney Tunes: Space Race**: the intro at 60 fps (40 before), races at about 50 (29 before) (#63).
- **Resident Evil 2 (Europe)**: The intro videos aren't great, but the gameplay is fine, just as fast as the USA version, and the display settings menu no longer causes slowdowns. (#50).
- **Tomb Raider: The Last Revelation** self-boot CDI copies now get the Windows CE speed-ups (#51).
- **Sega GT**: menus and 2D screens at 30 pictures a second, as on a Dreamcast (2 before) (#59).
- A lighter graphics renderer: most 3D games use less of the Xbox's time per picture.

**Fixed**

- **Speed Devils**: black screen after the intro (#56).
- **Soldier of Fortune**: white screen at startup, instead of the copyright and logo screens (#54).
- **Tomb Raider Chronicles**: the game stopped when Lara looked around (#52).
- **Looney Tunes: Space Race**: the characters were flat yellow shapes (#63).
- **Soulcalibur**: half of the screen brown for a moment in the intro (#55).
- **Vanishing Point**: bands across the screen when a car is overtaken (#60).

**Known issues**

- NeoGeo Battle Coliseum is not working yet.
- Looney Tunes: Space Race's races, Unreal Tournament and Dragon Riders stay below 60 fps in their heaviest scenes.

## 0.4.0 (2026-11-26)

**New**

- **True 16:9** (**Settings > Picture > Aspect ratio**):
  - **16:9**: for about 150 games (and the Atomiswave conversions of Knights of Valour and Faster than Speed), HarissaDC changes the game's own camera, so it shows a wider view at the TV's full resolution (1280x720). The game's 2D overlay (score, timer, menus) is stretched to 16:9. Other games are shown 4:3, with the sides filled by a blurred copy of the picture instead of black bars (**Sides**: Blurred or Black).
  - **16:9 wider view**: for any 3D game, shows what the game draws beyond its 4:3 edges. When a game leaves its sides empty, the picture goes back to 4:3 by itself.
  - **16:9 anamorphic**: for games that have their own 16:9 option (Wacky Races, Toy Commander...).
  - The choice can be made for one game only, like every setting.
- **Automatic updates**: when HarissaDC starts and a newer release is out, it offers to download and install it (A: Install, B: Not now). Only the emulator and the cheat database are replaced: your save states, memory cards, settings, games and box art are kept. This works from this version on, for the releases that follow.
- **Rename games** in the game list (RS), for example discs whose title shows up garbled.
- **Games as their own dashboard entries**: a shortcut folder with `datadir=` and `exitto=dashboard` in its `harissadc.ini` uses the main install's saves, settings and BIOS, and quits back to the dashboard (#39).
- **CD audio in real time** (**Settings > Advanced > CD audio**), for games whose CD music must keep its own pace.
- **Fewer frames when slow** (**Settings > Advanced**): when a game falls behind, it keeps its real speed and shows fewer pictures, instead of running in slow motion. It is on by default for the games that need it (all Windows CE games, Wacky Races, Draconus).

**Faster**

- **Windows CE games** now run at their real speed: **Urban Chaos** about 59 fps (30 before), **Tomb Raider: The Last Revelation** 59.5 (40), **Spirit of Speed 1937** about 56 (32), **Sega Rally 2**'s races and **Resident Evil 2** at 60 most of the time. They show fewer distinct pictures in their heaviest scenes.
- **Wacky Races**: its hub and races at 60 fps (41 to 50 before).
- **Alone in the Dark: The New Nightmare**: about 54 fps in play (45 before).

**Fixed**

- **Dragon Riders**: the notes were drawn on white boxes (#40).
- **Sonic Adventure 2**: sound effects that kept repeating, and dark lines under Sonic's feet when he falls.
- **Alone in the Dark**: sounds that looped.
- **Toy Commander** and **Re-Volt**: no music when started with Sega's BIOS (#45).
- **Sound**: after a slowdown, the sound no longer speeds up for a long time or cuts in small slices (#43).
- **Headhunter**: noise in the city sky (#49).
- **Spirit of Speed 1937**: the title, loading and pause screens (#47).
- **DX Game of Life**: its menus were drawn in a quarter of the screen.
- **Box art**: the main thumbnail server lost every Dreamcast picture; HarissaDC now uses its GitHub copy (#44), and the Atomiswave conversions and more games (`.7z` and `.zip` ones before their first start) now get their cover.

**Known issues**

- **Army Men: Sarge's Heroes**: its videos may freeze (#42).
- Unreal Tournament and Dragon Riders stay below 60 fps in their heaviest scenes.

## 0.3.0 (2026-11-20)

**Warning about achievements**: HarissaDC gives its own Xbox 360 achievements, written to
your Xbox profile. Achievements from a homebrew title on a profile that is used online can
get the account banned. If your profile goes online, do not use it with HarissaDC: use an
offline profile.

**New**

- Major rendering update, for every game: both renderers (the GPU renderer and the software
  one) were checked against each other on hundreds of test scenes, and the differences found
  were fixed: depth tests, polygon edges, clipping, shadows (modifier volumes), transparent
  and cut-out polygons, fog (the background's too), shading, bump mapping, render to texture
  (pictures that games draw into a texture), split screens and sprites. Many glitches in
  many games are gone.
- Achievements: RetroAchievements (off by default) in **Settings > Achievements**: sign in
  with the Xbox keyboard, achievements unlock as you play (softcore), with their badge and a
  notification; the in-game menu lists the game's achievements, unlocked ones first.
  HarissaDC also has its own Xbox 360 achievements (23, 1000 G), earned with your
  RetroAchievements progress (see the warning above). Achievements pause while a cheat is on.
- Cheats: the Dreamcast cheat database (libretro) is included in the `cheats` folder; turn
  cheats on and off from the in-game menu. Your own `.cht` or `.txt` files go in the same
  folder.
- Settings sorted into pages: Picture, Effects, Controls, Interface, Achievements and
  Advanced, from the game list and from the in-game menu.
- CDI disc images (DiscJuggler).
- Each game has its own memory card (`saves\vmu\`). **Settings > Advanced > Memory card**
  keeps one shared card instead.
- Controls: the sticks' directions can be given to any Dreamcast button or to the D-pad, and
  **Stick as D-pad** plays games made for the D-pad (Dino Crisis) with a stick.
- **Internal resolution** (Picture page): 1.5x (default) or 1x.
- The FPS display can show a panel with FPS, speed, CPU, RAM and resolution.
- Sega's BIOS (optional): copy your own Dreamcast BIOS (`dc_boot.bin` and `dc_flash.bin`)
  to the `HarissaDC\bios` folder and choose **Sega's** or **Sega's when present** in
  **Settings > Advanced > BIOS**: games then start with the Dreamcast's boot animation, as on
  the real console. Discs of every region start with it, and save states load whatever BIOS
  made them. HarissaDC's built-in BIOS stays the default: no BIOS file is needed.
- **Advanced**: audio margin.
- Consoles with a debugger attached (development tools) get a warning screen instead of a
  game frozen at its start.

**Faster**

- CPU emulation: Dragon Riders runs about 14% faster in its heavy scenes (about 44 fps,
  38 before), Unreal Tournament's split screen about 12% faster (about 35 fps, 32 before);
  other games gain too.
- Draconus: its forest now runs at full speed (about 26 fps before; the game shows fewer
  pictures, at its own pace).
- Ikaruga's logo runs at full speed; Grandia II's opening and first forest are faster.

**Fixed**

- Rendering in every game: see the rendering update above.
- Dragon Riders: after the first dialogue, the hero walked on the spot against the bed.
- Draconus: a dark blue sky and background instead of the fog.
- Wacky Races: black triangles over the menu panels.
- Unreal Tournament: the split screen showed only one player.
- Vigilante 8 2nd Offense: black panels in the menus.
- Yu Suzuki Game Works: black picture in its arcade games.
- Berserk: the ground and rocks behind the soldiers were wrongly shadowed.
- Rayman 2: dark wedges on the ground.
- Evil Twin no longer stops at its start.
- Loading a save state in a second game of the same session could freeze it.
- Some settings (vibration, V-Sync, texture filter, language...) could be lost when saved.

**Known issues**

- Windows CE games (Sega Rally 2, Worms World Party, Resident Evil 2...) are still slow in
  places.
- Unreal Tournament and Dragon Riders are below 60 fps in their heavy scenes.

## 0.2.2 (2026-11-06)

**Faster**

- Windows CE games: Sega Rally 2's races run at about 45-50 fps (about 36 before).
- Extreme Hunting 2 and Dirty Pigskin Football now run at full speed (about 40 and 31 fps
  before).
- Samurai Spirits Tenkaichi Kenkakuden: fights run at about 30-45 fps (about 20 before).
- Games that draw many polygons spend less time preparing each picture.

**Fixed**

- Samurai Spirits Tenkaichi Kenkakuden: the referee and parts of the background were drawn
  over the fighters.
- Berserk: in the intro, the horses fell over for a moment and the characters' limbs shook.
- Shenmue: the music suddenly became much louder a few seconds into a scene; a patch of sky
  flickered on the ground by the stones outside the house.
- Sound in every game: notes now fade in and out with the timing of the Dreamcast's sound
  chip (some ambient sounds rose late, then fell again).

**Known issues**

- Windows CE games (Sega Rally 2, Worms World Party, Resident Evil 2...) are still slow in
  places.
- Wacky Races runs its races at about 28 fps.

## 0.2.1 (2026-11-05)

**Fixed**

- Soulcalibur was slow in its fights: the game drew 20 pictures a second instead of 60
  (its frame timing was disturbed). It now runs at full speed.
- Sound lag: the sound was heard about half a second after the picture in every game. It
  now follows the picture closely (about 0.1 s), and stays in step after a slowdown.
- Capcom vs. SNK turned its picture on its side: the automatic orientation now only applies
  to the arcade conversions made for an upright screen. A new Orientation setting in
  Graphics (Auto, Normal, 90°, 270°) lets you choose it yourself.
- Extreme Hunting 2: the shot now lands under the sight (it landed far above it). The game
  now runs in 480p, as on the arcade machine it comes from. Start it without loading a save
  state made with an older version.
- Archives with long folder names: a cache extracted with the old version is extracted
  again automatically at the next start.

**Known issues**

- Windows CE games (Sega Rally 2, Worms World Party, Resident Evil 2...) are still slow in
  places: they run below full speed in their heaviest scenes.

## 0.2.0 (2026-11-04)

The source code is now published in this repository (GPL-2.0-only).

**New**

- Windows CE games: Sega Rally 2 races run at about 30-45 fps (it was a few frames a
  second), Resident Evil 2 plays its intro movies and reaches its title screen.
- Atomiswave conversions (`.zip` / `.7z` of a GDI) start, Metal Slug 6, The King of Fighters
  XI and others among them; `.zip` and `.7z` archives are extracted at the first start.
- Light gun: Ranger Mission, Sports Shooting USA, SEGA Clay Challenge and Extreme Hunting 2
  get their gun by themselves (left stick to aim, RT or A to fire). Other shooting games:
  `lightgun=1`.
- When the emulation runs below full speed the sound is stretched instead of cut.
- Games drawn for an upright screen are turned automatically (Animal Basket).
- Game list: LT / RT jump to the previous / next letter, B marks a favourite (listed
  first), the box art has a glow of its own colours.
- Box art: more covers found (other regions tried), a cover that could not be downloaded is
  tried again later, "Get box art for all games" stops at once without a network.
- Movies (Resident Evil 3, GTA 2) play at full speed.

- Music from the disc's audio tracks (CD audio): Quake III Arena, Unreal Tournament and
  the other games that play their music from the disc now have it.
- 16:9: the 3D is drawn wider (more of the scene on the sides). The aspect ratio is one
  setting: 4:3, 16:9 or 16:9 stretched.
- Settings: V-Sync (off / on / strict), texture filter (as the game, nearest, bilinear),
  FPS display with CPU load, memory and resolution; per player: stick dead zone,
  sensitivity and inverted axes.
- Hold BACK for 1.5 s to go back to the game list.
- The console region is chosen from each disc (the Region setting is gone).

**Fixed**

- Stereo was reversed (left and right swapped) in every game.
- House of the Dead 2 ran at 14 fps while loading and on its title screen: it now plays
  at full speed (games that keep asking the drive for its state no longer slow down).
- Marvel vs. Capcom showed a black screen: its screens are drawn now.
- Marvel vs. Capcom 2: characters sometimes showed cut and mixed pieces.
- Quake III Arena's menus ran at about 30 fps, Code: Veronica's title at 45: both
  run at full speed (games that wait by reading a timer no longer slow down).
- Code: Veronica's movies ran at 15 fps, now about 30.
- Games start faster (the waiting loop of the disc's boot program ran slowly).
- Save states made with earlier versions (0.1.0-dev) still load.
- The console froze in the second game started from the list (Crazy Taxi 2, Daytona USA)
  once the sound began to stretch.
- Wacky Races stayed on a black screen after its intro.
- Dirty Pigskin Football: the text of its play windows was not visible.
- GTA 2 stopped while loading its levels; it now runs at full speed.
- Resident Evil Code: Veronica no longer hangs on its memory card screen.

**Changed**

- The Graphics page is in a clearer order (picture, timing, look); presets set the
  texture filter too; options that need the GPU renderer are hidden with the software
  one.

## 0.1.0-dev (2026-10-20)

First build shared with the community.
