// Mods in the PoP Mod Manager's format (.jtmod files in the mods folder), for the in-game menu's Mods page.
//
// A mod replaces records of entries of the game's archive, prince.bf. The game's file is never written: the entries the
// chosen mods change are rebuilt in memory as the game starts and read in place of the archive's (kernel::FileOverlay).
//
// The format was worked out from the mods themselves; this is a reader of its own. Mods for the other Prince of Persia
// games are left out, and so are ones that use parts of the format this reader doesn't know (whole new entries).
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "app/app.h"

namespace mods {
extern std::string g_enabled;  // [mods] enabled: the chosen mods' file names, "|" between them

void Init();                                       // before the game boots
std::vector<app::ModRow> Rows();                   // GameInfo::mods
void Set(const std::string& file, bool on);        // GameInfo::mod_set
std::filesystem::path Folder();                    // GameInfo::mods_folder; made when it isn't there
// A script the running mods replace, with the procedures it calls: the archive has them in the code of other scripts.
struct Procedure { uint32_t id, at, size, text, texts; };  // bytes at..at+size of procs, and its script's texts in texts
struct Script {
    std::vector<uint8_t> code, procs, texts;  // instructions of 8 bytes
    std::vector<Procedure> procedures;
    uint32_t missing = 0;  // a procedure the archive doesn't have: the script can't be run
};
const Script* ScriptOf(uint32_t key);  // null when no running mod has the script; waits for the archive to be searched
}  // namespace mods
