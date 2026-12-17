# True Orb of Deception

`TrueOrb.dll` is a client DLL for World of Warcraft 1.12.1 (build 5875, the client Turtle WoW–based servers use). It makes the **Orb of Deception** show players as a real character of the race it picks, in their own gear and of their own sex.

Normally the Orb (spell 16739) turns you into one of 16 preset NPCs of the other faction, wearing that NPC's clothes and with its face and hair. With TrueOrb only your race changes: you keep your own gear and your own sex, and your skin, face and hair choices carry over to the new race.

TrueOrb does only this. It has no Lua functions, slash commands or settings, and it doesn't need any other DLL or addon.

## What changes, and what doesn't

- **Changes:** how players with the Orb's aura are drawn in your client, including the character panel and dressing room.
- **Stays the same:** everything else. `UnitRace` and other Lua APIs still report the player's real race. Players without the Orb, NPCs and character select aren't touched. Other people see whatever their own client shows.

## How it works

The Orb sets a player's display to a humanoid NPC display. That display has a "display extra" record (race, sex, baked skin, clothes), and its model is that NPC's body. For a player who has the Orb's aura, TrueOrb:

1. when the unit caches its display records (`0x60AFB0`), shows it the native display of the Orb's race in the player's own sex, so the body loads as a real character of that race with no NPC record;
2. when the model is built (`0x5FB200`), makes the display ID equal the native display ID for that one call, so the builder puts on the player's own gear;
3. in `CCharacterComponent::Init` (`0x476B90`), sets the race to the Orb's, and maps any skin, face or hair choice that race doesn't have onto one it does. The valid choices come from `ChrRaces.dbc`, `CharSections.dbc`, `CharHairGeosets.dbc` and `CharacterFacialHairStyles.dbc`, read from the client's MPQs;
4. makes the model race getter (`0x60C6A0`) report the Orb's race, so race-specific models such as helmets fit the body.

Sex is never changed. Every field change is undone before the hooked call returns, and TrueOrb never writes the race byte that `UnitRace` reads.

## Install

1. Download `TrueOrb.dll` from the [latest release](https://github.com/medarrow/True-Orb-of-Deception/releases/latest) and put it in the game folder, next to `WoW.exe`.
2. Add a line `TrueOrb.dll` to `dlls.txt` (read by [VanillaFixes](https://github.com/hannesmann/vanillafixes) or your server's launcher).
3. Restart the game.

## Building

Needs Visual Studio 2022 with the C++ x86 tools.

```
git clone --recursive https://github.com/medarrow/True-Orb-of-Deception.git
cd True-Orb-of-Deception
build.cmd
```

`build.cmd` produces `build\TrueOrb.dll` (32-bit, static runtime). It expects Visual Studio under `D:\Program Files\Microsoft Visual Studio\2022\Community`; change the `vcvars32.bat` path at the top if yours is elsewhere.

## Status

Not yet tested in game with the real Orb. The appearance fitting is the same code as [TrueMorph](https://github.com/medarrow/TrueMorph), which has been tested on all races.

## Related

- [TrueMorph](https://github.com/medarrow/TrueMorph): the same appearance fitting for any race morph done with [VanillaHelpers](https://github.com/isfir/VanillaHelpers), plus Lua functions to choose a look.
- [VanillaHelpersHelper](https://github.com/medarrow/VanillaHelpersHelper): an addon with a window and slash commands for VanillaHelpers morphs, including a Lua-based true Orb.

## Credits and license

- [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu, BSD 2-Clause license.
- Some client addresses were found by [VanillaHelpers](https://github.com/isfir/VanillaHelpers).

TrueOrb is released under the [MIT license](LICENSE).
