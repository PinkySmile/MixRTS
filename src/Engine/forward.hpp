//
// Created by PinkySmile on 28/03/2026.
//

#ifndef MIXRTS_FORWARD_HPP
#define MIXRTS_FORWARD_HPP


#include "Resources/MSVCMacros.hpp"

class GameObject;
class Animation;
class Upgrade;
class NetworkCombinedUI;
class ConditionalAnim;
class Cursor;
class CursorAnimation;
class DebugOverlay;
class DebugPanel;
class Mod;
class Faction;
class Player;
class UI;
class GameManager;
class Weapon;
class Warhead;
class Effect;
class MultiSound;
class Projectile;
struct Position;
struct FactionQueue;
struct ExtraSpawn;
struct MapState;
struct MapMetadata;
struct LoadedMap;
struct MapInfo;
struct PlayerState;
struct UIState;
struct PlayerQueue;
struct PlayerQueueEntry;
struct Game;
struct WeaponProjectile;
struct ShakeParams;
struct GameStartParams;
struct SaveStateFile;
struct StateLoadContext;
struct StateSaveContext;
namespace Lobby {
	class ClientConnection;
}
namespace Netplay {
	class Connection;
	class GameManagerSimulation;
	class RollbackMachine;
}


extern MYDLL_API Game *game;


#endif //MIXRTS_FORWARD_HPP
