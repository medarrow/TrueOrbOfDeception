# TrueOrb

A client DLL for World of Warcraft 1.12.1 (build 5875, the client Turtle WoW–based servers use). It makes the **Orb of Deception** show players as a real character of the race it picks, in their own gear.

Normally the Orb (spell 16739) turns you into one of 16 preset NPCs of the other faction, wearing that NPC's clothes and with its face and hair. With TrueOrb you keep your own gear, and your own skin, face and hair choices carry over to the new race.

TrueOrb does only this. It has no Lua functions, slash commands or settings, and it doesn't need any other DLL or addon.

## What changes, and what doesn't

- **Changes:** how players with the Orb's aura are drawn in your client, including the character panel and dressing room.
- **Stays the same:** everything else. `UnitRace` and other Lua APIs still report the player's real race. Players without the Orb, NPCs and character select aren't touched. Other people see whatever their own client shows.

## How it works

The Orb transforms a player into a humanoid NPC display, which carries a "display extra" record: race, sex, baked skin and clothes. The client's model builder (`0x5FB200`) normally builds that NPC. While it runs for a player who has the Orb's aura, TrueOrb:

1. answers "no display extra" (`0x60C690`), so the builder takes the player branch and uses the player's own skin, face and hair;
2. makes the display ID equal the native display ID for that one call, so the builder puts on the player's own gear instead of the NPC's clothes;
3. in `CCharacterComponent::Init` (`0x476B90`), sets race and sex to the Orb's, and maps any skin, face or hair choice that race doesn't have onto one it does. The valid choices come from `CharSections.dbc`, `CharHairGeosets.dbc` and `CharacterFacialHairStyles.dbc`, read from the client's MPQs.

The race and sex getters still read the display extra, so race-specific models such as helmets use the Orb's race. Every change is undone when the builder returns. TrueOrb never writes the race byte that `UnitRace` reads.

## Install

1. Download `TrueOrb.dll` from the [latest release](https://github.com/medarrow/TrueOrb/releases/latest) and put it in the game folder, next to `WoW.exe`.
2. Add a line `TrueOrb.dll` to `dlls.txt` (read by [VanillaFixes](https://github.com/hannesmann/vanillafixes) or your server's launcher).
3. Restart the game.

## Building

Needs Visual Studio 2022 with the C++ x86 tools.

```
git clone --recursive https://github.com/medarrow/TrueOrb.git
cd TrueOrb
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
