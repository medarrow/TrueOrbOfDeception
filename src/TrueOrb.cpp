// TrueOrb: the Orb of Deception (spell 16739) shows players as a real character of the race it picks, in
// their own gear, instead of as one of its preset NPCs in the NPC's clothes.
//
// The Orb transforms a player into a humanoid NPC display. Such a display carries a "display extra" record
// (race, sex, baked skin, clothes), and the client's model builder (CGUnit_C at 0x5FB200) then builds the
// NPC: the baked skin and the record's clothes. While that builder runs for a player who has the Orb's aura,
// TrueOrb:
//   1. answers "no display extra" (0x60C690), so the builder takes the player branch (own skin, face, hair);
//   2. makes the display ID equal the native display ID for that call, so the builder puts on the player's
//      own gear instead of the record's clothes;
//   3. in CCharacterComponent::Init (0x476B90), swaps race and sex for the Orb's, and maps any skin, face or
//      hair choice that race doesn't have onto one it does (CharSections, CharHairGeosets and
//      CharacterFacialHairStyles.dbc, read from the client's MPQs).
// The race and sex getters still read the display extra, so helmets and the like use the Orb's race too.
// Nothing changes outside that one build, and nothing at all for players without the Orb.
//
// Offsets are for the 1.12.1 (5875) client used by Turtle-based servers. MIT license, see LICENSE.

#include <windows.h>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <set>
#include <vector>

#include "MinHook.h"

namespace Off {
enum : uintptr_t {
    UNIT_BUILD_COMPONENT = 0x5FB200, // void __thiscall CGUnit_C::BuildCharacterComponent()
    UNIT_HAS_DISPLAY_EXTRA = 0x60C690, // bool __thiscall CGUnit_C::HasDisplayExtra()
    COMPONENT_INIT = 0x476B90,       // void __thiscall CCharacterComponent::Init(ComponentData *)
    SFILE_OPEN = 0x6477A0,
    SFILE_READ = 0x648460,
    SFILE_CLOSE = 0x648730,
};
} // namespace Off

static const uint32_t ORB_SPELL = 16739;

// CGUnit_C
static const uint32_t UNIT_DATA = 0x8;            // descriptor fields
static const uint32_t UNIT_DISPLAY_EXTRA = 0xB38; // CreatureDisplayInfoExtra record, or null
// descriptor fields (index * 4)
static const uint32_t DATA_TYPEMASK = 0x8;        // OBJECT_FIELD_TYPE
static const uint32_t DATA_AURAS = 0xBC;          // UNIT_FIELD_AURA, 48 spell IDs
static const uint32_t DATA_DISPLAYID = 0x20C;     // UNIT_FIELD_DISPLAYID
static const uint32_t DATA_NATIVEDISPLAYID = 0x210;
static const uint32_t TYPEMASK_PLAYER = 0x10;
// CreatureDisplayInfoExtra
static const uint32_t EXTRA_RACE = 0x4;
static const uint32_t EXTRA_SEX = 0x8;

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

// ---- which choices each race has ------------------------------------------------------------------------

struct RaceSex {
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
    Dbc sections, hair, facial;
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
    LoadTables();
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

// ---- hooks ---------------------------------------------------------------------------------------------

using BuildComponent_t = void(__fastcall *)(void *unit, void *edx);
using HasDisplayExtra_t = int(__fastcall *)(void *unit, void *edx);
using ComponentInit_t = void(__fastcall *)(void *component, void *edx, ComponentData *data);
static BuildComponent_t BuildComponent_o = nullptr;
static HasDisplayExtra_t HasDisplayExtra_o = nullptr;
static ComponentInit_t ComponentInit_o = nullptr;

// the Orb player whose model is being built, and the race and sex the Orb picked
static void *g_orbUnit = nullptr;
static uint32_t g_orbRace = 0, g_orbSex = 0;

static bool HasOrbAura(void *data) {
    for (uint32_t i = 0; i < 48; i++)
        if (At<uint32_t>(data, DATA_AURAS + i * 4) == ORB_SPELL)
            return true;
    return false;
}

static void __fastcall BuildComponent_h(void *unit, void *edx) {
    void *data = At<void *>(unit, UNIT_DATA);
    void *extra = At<void *>(unit, UNIT_DISPLAY_EXTRA);
    if (!data || !extra || !(At<uint32_t>(data, DATA_TYPEMASK) & TYPEMASK_PLAYER) || !HasOrbAura(data))
        return BuildComponent_o(unit, edx);

    void *const savedUnit = g_orbUnit;
    const uint32_t savedRace = g_orbRace, savedSex = g_orbSex;
    g_orbUnit = unit;
    g_orbRace = At<uint32_t>(extra, EXTRA_RACE);
    g_orbSex = At<uint32_t>(extra, EXTRA_SEX);
    // display == native makes the builder dress the player in their own gear
    uint32_t &native = At<uint32_t>(data, DATA_NATIVEDISPLAYID);
    const uint32_t savedNative = native;
    native = At<uint32_t>(data, DATA_DISPLAYID);

    BuildComponent_o(unit, edx);

    native = savedNative;
    g_orbUnit = savedUnit;
    g_orbRace = savedRace;
    g_orbSex = savedSex;
}

static int __fastcall HasDisplayExtra_h(void *unit, void *edx) {
    if (unit == g_orbUnit && unit != nullptr)
        return 0;
    return HasDisplayExtra_o(unit, edx);
}

static void __fastcall ComponentInit_h(void *component, void *edx, ComponentData *data) {
    if (g_orbUnit == nullptr || data == nullptr)
        return ComponentInit_o(component, edx, data);
    ComponentData copy = *data;
    copy.race = g_orbRace;
    copy.sex = g_orbSex;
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
        if (!Hook(Off::UNIT_BUILD_COMPONENT, reinterpret_cast<void *>(&BuildComponent_h), BuildComponent_o) ||
            !Hook(Off::UNIT_HAS_DISPLAY_EXTRA, reinterpret_cast<void *>(&HasDisplayExtra_h), HasDisplayExtra_o) ||
            !Hook(Off::COMPONENT_INIT, reinterpret_cast<void *>(&ComponentInit_h), ComponentInit_o))
            return FALSE;
    } else if (reason == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}
