// True Orb of Deception (TrueOrb.dll): the Orb of Deception (spell 16739) shows players as a real character
// of the race it picks, in their own gear and of their own sex, instead of as one of its preset NPCs.
//
// The Orb sets a player's display to a humanoid NPC display. That display has a "display extra" record
// (race, sex, baked skin, clothes), and its model is that NPC's body. For a player who has the Orb's aura,
// TrueOrb:
//   1. when the unit caches its display records (0x60AFB0) and when it asks for its model file (0x600320),
//      hands it the record of the Orb race's own display in the player's sex: the body loads as a real
//      character of that race and sex, with no NPC record;
//   2. when the model is built (0x5FB200), makes the display ID equal the native display ID for that one
//      call, so the builder puts on the player's own gear;
//   3. in CCharacterComponent::Init (0x476B90), sets the race to the Orb's and maps any skin, face or hair
//      choice that race doesn't have onto one it does (CharSections, CharHairGeosets and
//      CharacterFacialHairStyles.dbc, read from the client's MPQs);
//   4. makes the model race getter (0x60C6A0) report the Orb's race, so helmets and the like fit the body.
// Sex is never changed. The one field change (native display during the build) and the table changes
// are undone before the hooked call returns, and the race byte UnitRace reads is never written. Players without the Orb are untouched.
//
// Offsets are for the 1.12.1 (5875) client used by Turtle-based servers. MIT license, see LICENSE.

#include <windows.h>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

#include "MinHook.h"

namespace Off {
enum : uintptr_t {
    UNIT_CACHE_DISPLAY = 0x60AFB0,   // void __thiscall CGUnit_C::CacheDisplayRecords()
    UNIT_BUILD_COMPONENT = 0x5FB200, // void __thiscall CGUnit_C::BuildCharacterComponent()
    UNIT_GET_MODEL_RACE = 0x60C6A0,  // int __thiscall CGUnit_C::GetModelRace(): extra's race, else own
    UNIT_GET_MODEL_PATH = 0x600320,  // const char *__thiscall CGUnit_C::GetModelPath() (vtable +0x28)
    COMPONENT_INIT = 0x476B90,       // void __thiscall CCharacterComponent::Init(ComponentData *)
    DISPLAY_DB_RECORDS = 0xC0DE90,   // CreatureDisplayInfo: record pointers by ID
    DISPLAY_DB_MAX_ID = 0xC0DE94,
    EXTRA_DB_RECORDS = 0xC0DEA4,     // CreatureDisplayInfoExtra: record pointers by ID
    EXTRA_DB_MAX_ID = 0xC0DEA8,
    SFILE_OPEN = 0x6477A0,
    SFILE_READ = 0x648460,
    SFILE_CLOSE = 0x648730,
};
} // namespace Off

static const uint32_t ORB_SPELL = 16739;

// CGUnit_C
static const uint32_t UNIT_DATA = 0x8; // descriptor fields
static const uint32_t UNIT_GUID = 0x30;
// descriptor fields (index * 4)
static const uint32_t DATA_TYPEMASK = 0x8;  // OBJECT_FIELD_TYPE
static const uint32_t DATA_AURAS = 0xBC;    // UNIT_FIELD_AURA, 48 spell IDs
static const uint32_t DATA_SEX = 0x92;      // UNIT_FIELD_BYTES_0, byte 2
static const uint32_t DATA_DISPLAYID = 0x20C;
static const uint32_t DATA_NATIVEDISPLAYID = 0x210;
static const uint32_t TYPEMASK_PLAYER = 0x10;
// records
static const uint32_t DISPLAY_EXTRA_ID = 0xC; // CreatureDisplayInfo.extendedDisplayInfoID
static const uint32_t EXTRA_RACE = 0x4;       // CreatureDisplayInfoExtra.race

#pragma pack(push, 1)
struct ComponentData {
    uint32_t race;
    uint32_t sex;
    uint32_t hairColor;
    uint32_t skin;
    uint32_t unk10;
    uint32_t face;
    uint32_t facialHair;
    uint32_t hairStyle;
    uint8_t rest[0x16C - 0x20];
};
#pragma pack(pop)
static_assert(sizeof(ComponentData) == 0x16C, "ComponentData size");

using SFileOpen_t = int(__stdcall *)(const char *name, void **file);
using SFileRead_t = int(__stdcall *)(void *file, void *buf, uint32_t n, uint32_t *read, void *, void *);
using SFileClose_t = int(__stdcall *)(void *file);
static const auto SFileOpen = reinterpret_cast<SFileOpen_t>(Off::SFILE_OPEN);
static const auto SFileRead = reinterpret_cast<SFileRead_t>(Off::SFILE_READ);
static const auto SFileClose = reinterpret_cast<SFileClose_t>(Off::SFILE_CLOSE);

template <typename T> static T &At(void *base, uint32_t off) {
    return *reinterpret_cast<T *>(reinterpret_cast<uint8_t *>(base) + off);
}
template <typename T> static T &Global(uintptr_t addr) { return *reinterpret_cast<T *>(addr); }

// ---- tables from the client's DBCs ----------------------------------------------------------------------

struct RaceSex {
    uint32_t nativeDisplay = 0;                        // ChrRaces male / female display
    std::set<uint32_t> skins;                          // CharSections type 0, variation 0: colors
    std::map<uint32_t, std::set<uint32_t>> faces;      // skin -> CharSections type 1 variations
    std::set<uint32_t> hairStyles;                     // CharHairGeosets variations
    std::map<uint32_t, std::set<uint32_t>> hairColors; // style -> CharSections type 3 colors
    std::set<uint32_t> anyHairColors;
    std::set<uint32_t> facialHair;                     // CharacterFacialHairStyles variations
};
static std::map<uint32_t, RaceSex> g_tables; // key race * 2 + sex
static bool g_tablesTried = false;

struct Dbc {
    uint32_t count = 0, recSize = 0;
    std::vector<uint8_t> data;
    uint32_t Get(uint32_t rec, uint32_t field) const {
        return *reinterpret_cast<const uint32_t *>(&data[20 + rec * recSize + field * 4]);
    }
};

static bool ReadDbc(const char *name, Dbc &out) {
    void *file = nullptr;
    if (!SFileOpen(name, &file) || !file)
        return false;
    uint32_t header[5] = {};
    bool ok = SFileRead(file, header, sizeof(header), nullptr, nullptr, nullptr) != 0 &&
              header[0] == 0x43424457; // 'WDBC'
    if (ok) {
        out.count = header[1];
        out.recSize = header[3];
        const uint32_t body = out.count * out.recSize + header[4];
        out.data.resize(20 + body);
        memcpy(out.data.data(), header, 20);
        ok = SFileRead(file, out.data.data() + 20, body, nullptr, nullptr, nullptr) != 0;
    }
    SFileClose(file);
    return ok;
}

static void LoadTables() {
    if (g_tablesTried)
        return;
    g_tablesTried = true;
    Dbc races, sections, hair, facial;
    if (ReadDbc("DBFilesClient\\ChrRaces.dbc", races)) {
        // id, flags, faction, explorationSound, maleDisplay, femaleDisplay, ...
        for (uint32_t i = 0; i < races.count; i++) {
            g_tables[races.Get(i, 0) * 2 + 0].nativeDisplay = races.Get(i, 4);
            g_tables[races.Get(i, 0) * 2 + 1].nativeDisplay = races.Get(i, 5);
        }
    }
    if (ReadDbc("DBFilesClient\\CharSections.dbc", sections)) {
        // id, race, sex, type, variation, color, tex1, tex2, tex3, flags
        for (uint32_t i = 0; i < sections.count; i++) {
            RaceSex &t = g_tables[sections.Get(i, 1) * 2 + sections.Get(i, 2)];
            const uint32_t type = sections.Get(i, 3), var = sections.Get(i, 4), color = sections.Get(i, 5);
            if (type == 0 && var == 0)
                t.skins.insert(color);
            else if (type == 1)
                t.faces[color].insert(var);
            else if (type == 3) {
                t.hairColors[var].insert(color);
                t.anyHairColors.insert(color);
            }
        }
    }
    if (ReadDbc("DBFilesClient\\CharHairGeosets.dbc", hair)) {
        // id, race, sex, variation, geoset, showScalp
        for (uint32_t i = 0; i < hair.count; i++)
            g_tables[hair.Get(i, 1) * 2 + hair.Get(i, 2)].hairStyles.insert(hair.Get(i, 3));
    }
    if (ReadDbc("DBFilesClient\\CharacterFacialHairStyles.dbc", facial)) {
        // race, sex, variation, geosets...
        for (uint32_t i = 0; i < facial.count; i++)
            g_tables[facial.Get(i, 0) * 2 + facial.Get(i, 1)].facialHair.insert(facial.Get(i, 2));
    }
}

// the value itself when the race has it, else one picked by it (the same one every time)
static uint32_t Fit(uint32_t value, const std::set<uint32_t> &valid) {
    if (valid.empty() || valid.count(value))
        return value;
    auto it = valid.begin();
    std::advance(it, value % valid.size());
    return *it;
}

static void FitToRace(ComponentData &cd) {
    const auto itTable = g_tables.find(cd.race * 2 + cd.sex);
    if (itTable == g_tables.end())
        return;
    const RaceSex &t = itTable->second;
    cd.skin = Fit(cd.skin, t.skins);
    const auto itFaces = t.faces.find(cd.skin);
    if (itFaces != t.faces.end())
        cd.face = Fit(cd.face, itFaces->second);
    cd.hairStyle = Fit(cd.hairStyle, t.hairStyles);
    const auto itColors = t.hairColors.find(cd.hairStyle);
    cd.hairColor = Fit(cd.hairColor, itColors != t.hairColors.end() ? itColors->second : t.anyHairColors);
    cd.facialHair = Fit(cd.facialHair, t.facialHair);
}

// ---- Orb players ---------------------------------------------------------------------------------------

struct OrbLook {
    uint32_t race; // the race the Orb picked
    uint32_t body; // that race's own display in the player's sex
};
static std::unordered_map<uint64_t, OrbLook> g_orb; // player GUID -> look

static bool HasOrbAura(void *data) {
    for (uint32_t i = 0; i < 48; i++)
        if (At<uint32_t>(data, DATA_AURAS + i * 4) == ORB_SPELL)
            return true;
    return false;
}

// the race of a display's NPC record, or 0
static uint32_t DisplayExtraRace(uint32_t displayId) {
    if (displayId > Global<uint32_t>(Off::DISPLAY_DB_MAX_ID))
        return 0;
    void *display = Global<void **>(Off::DISPLAY_DB_RECORDS)[displayId];
    if (!display)
        return 0;
    const uint32_t extraId = At<uint32_t>(display, DISPLAY_EXTRA_ID);
    if (extraId == 0 || extraId > Global<uint32_t>(Off::EXTRA_DB_MAX_ID))
        return 0;
    void *extra = Global<void **>(Off::EXTRA_DB_RECORDS)[extraId];
    return extra ? At<uint32_t>(extra, EXTRA_RACE) : 0;
}

static bool IsPlayer(void *data) { return (At<uint32_t>(data, DATA_TYPEMASK) & TYPEMASK_PLAYER) != 0; }

// the look of a unit TrueOrb is showing as a real character, or null
static const OrbLook *OrbLookOf(void *unit) {
    if (g_orb.empty() || !unit)
        return nullptr;
    const auto it = g_orb.find(At<uint64_t>(unit, UNIT_GUID));
    return it != g_orb.end() ? &it->second : nullptr;
}
static uint32_t OrbRaceOf(void *unit) {
    const OrbLook *look = OrbLookOf(unit);
    return look ? look->race : 0;
}

// Points the display table's entry for the unit's (Orb) display at the body's record until destroyed: code
// that looks the display up then gets the body. The unit's own fields are never changed, so nothing can
// pick up a stand-in value.
struct BodyRecord {
    void **slot = nullptr;
    void *saved = nullptr;
    BodyRecord(void *data, uint32_t body) {
        const uint32_t display = At<uint32_t>(data, DATA_DISPLAYID);
        const uint32_t maxId = Global<uint32_t>(Off::DISPLAY_DB_MAX_ID);
        void **records = Global<void **>(Off::DISPLAY_DB_RECORDS);
        if (display > maxId || body > maxId || !records[body])
            return;
        slot = &records[display];
        saved = *slot;
        *slot = records[body];
    }
    ~BodyRecord() {
        if (slot)
            *slot = saved;
    }
    bool Ok() const { return slot != nullptr; }
};

// ---- hooks ---------------------------------------------------------------------------------------------

using UnitThiscall_t = void(__fastcall *)(void *unit, void *edx);
using GetModelRace_t = uint32_t(__fastcall *)(void *unit, void *edx);
using GetModelPath_t = const char *(__fastcall *)(void *unit, void *edx);
using ComponentInit_t = void(__fastcall *)(void *component, void *edx, ComponentData *data);
static UnitThiscall_t CacheDisplay_o = nullptr;
static UnitThiscall_t BuildComponent_o = nullptr;
static GetModelRace_t GetModelRace_o = nullptr;
static GetModelPath_t GetModelPath_o = nullptr;
static ComponentInit_t ComponentInit_o = nullptr;

static uint32_t g_buildRace = 0; // Orb race of the player whose model is being built, 0 otherwise

static void __fastcall CacheDisplay_h(void *unit, void *edx) {
    void *data = At<void *>(unit, UNIT_DATA);
    if (!data || !IsPlayer(data))
        return CacheDisplay_o(unit, edx);
    const uint64_t guid = At<uint64_t>(unit, UNIT_GUID);
    const uint32_t race = HasOrbAura(data) ? DisplayExtraRace(At<uint32_t>(data, DATA_DISPLAYID)) : 0;
    uint32_t body = 0;
    if (race) {
        LoadTables();
        const auto it = g_tables.find(race * 2 + At<uint8_t>(data, DATA_SEX));
        if (it != g_tables.end())
            body = it->second.nativeDisplay;
    }
    if (body) {
        // cache the records of the Orb race's own body in the player's sex instead of the NPC's
        BodyRecord swap(data, body);
        if (swap.Ok()) {
            g_orb[guid] = {race, body};
            return CacheDisplay_o(unit, edx);
        }
    }
    g_orb.erase(guid);
    CacheDisplay_o(unit, edx);
}

static const char *__fastcall GetModelPath_h(void *unit, void *edx) {
    const OrbLook *look = OrbLookOf(unit);
    if (!look)
        return GetModelPath_o(unit, edx);
    BodyRecord swap(At<void *>(unit, UNIT_DATA), look->body);
    return GetModelPath_o(unit, edx);
}

static void __fastcall BuildComponent_h(void *unit, void *edx) {
    const uint32_t race = OrbRaceOf(unit);
    if (race == 0)
        return BuildComponent_o(unit, edx);
    void *data = At<void *>(unit, UNIT_DATA);
    // display == native makes the builder dress the player in their own gear
    uint32_t &native = At<uint32_t>(data, DATA_NATIVEDISPLAYID);
    const uint32_t savedNative = native, savedBuildRace = g_buildRace;
    native = At<uint32_t>(data, DATA_DISPLAYID);
    g_buildRace = race;
    BuildComponent_o(unit, edx);
    g_buildRace = savedBuildRace;
    native = savedNative;
}

static uint32_t __fastcall GetModelRace_h(void *unit, void *edx) {
    const uint32_t race = OrbRaceOf(unit);
    return race ? race : GetModelRace_o(unit, edx);
}

static void __fastcall ComponentInit_h(void *component, void *edx, ComponentData *data) {
    if (g_buildRace == 0 || data == nullptr)
        return ComponentInit_o(component, edx, data);
    ComponentData copy = *data;
    copy.race = g_buildRace;
    FitToRace(copy);
    ComponentInit_o(component, edx, &copy);
}

// ---- entry ---------------------------------------------------------------------------------------------

template <typename T> static bool Hook(uintptr_t target, void *detour, T &original) {
    return MH_CreateHook(reinterpret_cast<void *>(target), detour, reinterpret_cast<void **>(&original)) ==
               MH_OK &&
           MH_EnableHook(reinterpret_cast<void *>(target)) == MH_OK;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        if (MH_Initialize() != MH_OK)
            return FALSE;
        if (!Hook(Off::UNIT_CACHE_DISPLAY, reinterpret_cast<void *>(&CacheDisplay_h), CacheDisplay_o) ||
            !Hook(Off::UNIT_BUILD_COMPONENT, reinterpret_cast<void *>(&BuildComponent_h), BuildComponent_o) ||
            !Hook(Off::UNIT_GET_MODEL_RACE, reinterpret_cast<void *>(&GetModelRace_h), GetModelRace_o) ||
            !Hook(Off::UNIT_GET_MODEL_PATH, reinterpret_cast<void *>(&GetModelPath_h), GetModelPath_o) ||
            !Hook(Off::COMPONENT_INIT, reinterpret_cast<void *>(&ComponentInit_h), ComponentInit_o))
            return FALSE;
    } else if (reason == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}
