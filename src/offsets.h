// offsets.h - raw RVAs into GameAssembly.dll.
//
// Everything here is tied to ONE game build: International Basketball Manager 26
// v1.1.1 (Unity 6, il2cpp, GameAssembly.dll = 50 258 432 bytes). Steam updates
// or "verify integrity" replace the file and every number below stops matching -
// the DLL then logs "INSTALL ... unexpected bytes" and does nothing.
//
// How these were found: il2cpp dump (Il2CppDumper) for class/field layout, then
// a RVA-aware disassembler over GameAssembly.dll for the call sites. RVA = file
// offset of the method body inside GameAssembly.dll; the DLL adds the module
// base at runtime.
//
// Bump IBM26_GAME_VERSION + this header when the game build changes.

#pragma once

#define IBM26_GAME_VERSION "1.1.1"

static const uintptr_t OFF_SET_MATCH_RESULT = 0x5CEA30;
static const uintptr_t OFF_ID_TEAM_A = 0x30;   // CMatch._id_team_a
static const uintptr_t OFF_ID_TEAM_B = 0x38;   // CMatch._id_team_b
static const uintptr_t OFF_POINTS   = 0x30;    // CStats_match_bplayer._points
static const uintptr_t OFF_DIRTY    = 0x68;    // CStats_match_bplayer.dirty

static const uintptr_t OFF_SAVE_MATCH      = 0x556230;  // SIMULATOR_LINKER.SaveMatch(bool)
static const uintptr_t OFF_SAVE_MATCH_CALL = 0x5E264C;  // live end: call SaveMatch(false)
static const uintptr_t OFF_QUARTER_POINTS_CALL = 0x7CC834; // OnMatchQuarterEnd: call GetPuntosLocal
static const uintptr_t OFF_QUARTER_POINTS_NEXT = 0x7CC839; // continuation after that call
static const uintptr_t OFF_SAVE_MATCH_NEXT = 0x5E2651;     // continuation after SaveMatch(false)
static const uintptr_t OFF_AUTO_SAVE_CALL  = 0x555DEB;  // PlayMatchAuto: call SaveMatch(false)
static const uintptr_t OFF_AUTO_SAVE_NEXT  = 0x555DF0;  // continuation after that call
static const uintptr_t OFF_GET_PUNTOS_LOCAL = 0x546CA0; // clsPartido.GetPuntosLocal()
static const uintptr_t OFF_GET_MATCH       = 0x554380;  // SIMULATOR_LINKER.GetMatch()
static const uintptr_t OFF_GET_JUGADORES   = 0x542320;  // clsEquipo.GetJugadores_List(bool)
static const uintptr_t OFF_HAS_MATCH_ENDED = 0x5551B0;  // SIMULATOR_LINKER.HasMatchEnded()

// GetMatch/HasMatchEnded read the SIMULATOR_LINKER statics through this global
// (Il2CppClass*), then [class+0xB8] -> static fields: +0x20 match state,
// +0x38 quarter index (0-based), +0x4C quarters in the game.
static const uintptr_t OFF_LINKER_CLASS    = 0x2B9F940;

// ---- simulator model (clsPartido / clsEquipo / clsJugador / clsEstadistica)
static const uintptr_t OFF_MODEL_EQ_A   = 0x18;   // clsPartido.nEquipoLocal
static const uintptr_t OFF_MODEL_EQ_B   = 0x20;   // clsPartido.nEquipoVisitante
static const uintptr_t OFF_UI_MATCH     = 0xA0;   // UIPart_Simulator_Partido_Info.match
static const uintptr_t OFF_EQ_ID        = 0x10;   // clsEquipo.lID
static const uintptr_t OFF_EQ_LIST      = 0x50;   // clsEquipo.nJugadores_ListAux (List<clsJugador>)
static const uintptr_t OFF_LIST_ITEMS   = 0x10;   // List<T>._items
static const uintptr_t OFF_LIST_SIZE    = 0x18;   // List<T>._size
static const uintptr_t OFF_JUG_ID       = 0x10;   // clsJugador.lID
static const uintptr_t OFF_JUG_EST      = 0x98;   // clsJugador.nEstadistica (clsEstadistica)
static const uintptr_t OFF_EST_MIN      = 0x30;   // clsEstadistica.dMinutos (float)
static const uintptr_t OFF_EST_INT2     = 0x34;   // clsEstadistica.iIntentos2
static const uintptr_t OFF_EST_CAN2     = 0x38;   // clsEstadistica.iCanastas2
static const uintptr_t OFF_EST_INT3     = 0x3C;   // clsEstadistica.iIntentos3
static const uintptr_t OFF_EST_CAN3     = 0x40;   // clsEstadistica.iCanastas3
static const uintptr_t OFF_EST_INT1     = 0x44;   // clsEstadistica.iIntentos1
static const uintptr_t OFF_EST_CAN1     = 0x48;   // clsEstadistica.iCanastas1
static const uintptr_t OFF_EST_DREB     = 0x4C;   // clsEstadistica.iRebotesDefensivos
static const uintptr_t OFF_EST_OREB     = 0x50;   // clsEstadistica.iRebotesOfensivos
static const uintptr_t OFF_EST_AST      = 0x54;   // clsEstadistica.iAsistencias
static const uintptr_t OFF_EST_STL      = 0x58;   // clsEstadistica.iRecuperaciones
static const uintptr_t OFF_EST_TO       = 0x5C;   // clsEstadistica.iPerdidas
static const uintptr_t OFF_EST_BLK      = 0x60;   // clsEstadistica.iTapones
static const uintptr_t OFF_EST_PF_D     = 0x68;   // clsEstadistica.iFaltasDefensivas
static const uintptr_t OFF_EST_PF_O     = 0x6C;   // clsEstadistica.iFaltasOfensivas
