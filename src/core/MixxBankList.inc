// mixx's own preset banks (core/LynxBanks.h): one line per engine, MIXX_BANK (<InstrumentKind name>, <factory>).
// The factory is defined in mixx::banks by the engine's bank file (add that file to CMakeLists.txt,
// scripts/build-local.sh CORE and scripts/build-windows-zig.sh next to src/core/LynxBanks.cpp).
MIXX_BANK (toxic, toxicBank)       // core/ToxicBank.cpp (round 168n)
MIXX_BANK (poizone, poizoneBank)   // core/PoiZoneBank.cpp (round 168n)
MIXX_BANK (fruitkick, fruitKickBank)   // core/DrumBanks.cpp (round 168p)
MIXX_BANK (plucked, pluckedBank)       // core/DrumBanks.cpp (round 168p)
MIXX_BANK (drumpad, drumpadBank)       // core/DrumBanks.cpp (round 168p)
MIXX_BANK (sakura, sakuraBank)         // core/DrumBanks.cpp (round 168p)
MIXX_BANK (drumaxx, drumaxxBank)       // core/DrumBanks.cpp (round 168p)
MIXX_BANK (drumsynth, drumSynthBank)   // core/DrumBanks.cpp (round 168p)
MIXX_BANK (harmless, harmlessBank) // core/HarmlessBank.cpp (round 168o)
MIXX_BANK (dx10, dx10Bank)         // core/Dx10Bank.cpp (round 168o)
MIXX_BANK (simsynth, simSynthBank) // core/SimSynthBank.cpp (round 168o)
MIXX_BANK (beepmap, beepMapBank)       // core/BeepMapBank.cpp (round 168q)
MIXX_BANK (granulizer, granulizerBank) // core/GranulizerBank.cpp (round 168q)
