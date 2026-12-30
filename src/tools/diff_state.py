#!/usr/bin/env python3
"""Compare two MixRTS .state files.

Differences are printed like the fighting game's printDifference: a section
header with its byte offset, then one line per field that does not match,

    object[2] @4812
    object[2]: GameObject::_position: (12, 4) vs (12, 5)

A count that does not match stops the walk. The bytes after it belong to
different fields, so later lines would be noise.
"""

import argparse
import struct
import sys


MAGIC = 0x45544153
VERSION = 1
STATE_VERSION = 4
NULL_REF = 0xFFFFFFFF

ORDER_NAMES = (
	"Spin", "Turn", "Move", "Deploy", "SelfDestruct", "Harvest", "HarvestClose",
	"Dump", "MoveCheck", "AttackUnit", "AttackPos", "Finish", "Pickup", "WaitPickup",
	"Die", "Delivery", "ExecCb", "KeepMoving", "KeepMovingDie", "FreeQueue",
)


class StateError(Exception):
	pass


def fmt_bool(value):
	if value == 0:
		return "false"
	if value == 1:
		return "true"
	return str(value)


def fmt_f32(bits):
	value = struct.unpack("<f", struct.pack("<I", bits & 0xFFFFFFFF))[0]
	return format(value, ".9g")


def fmt_f64(bits):
	value = struct.unpack("<d", struct.pack("<Q", bits & 0xFFFFFFFFFFFFFFFF))[0]
	return format(value, ".9g")


def fmt_ref(value):
	if value == NULL_REF:
		return "null"
	return str(value)


def fmt_vec2(fmt_part, value):
	return f"({fmt_part(value[0])}, {fmt_part(value[1])})"


class Cursor:
	def __init__(self, data, label):
		self.data = data
		self.label = label
		self.i = 0

	def _take(self, size):
		if self.i + size > len(self.data):
			raise StateError(f"{self.label}: truncated state at offset {self.i}, need {size} more byte(s)")
		chunk = self.data[self.i:self.i + size]
		self.i += size
		return chunk

	def u8(self):
		return self._take(1)[0]

	def u32(self):
		return struct.unpack("<I", self._take(4))[0]

	def u64(self):
		return struct.unpack("<Q", self._take(8))[0]

	def i32(self):
		return struct.unpack("<i", self._take(4))[0]

	def raw(self, size):
		return self._take(size)


class Diff:
	def __init__(self, left, right):
		self.left = left
		self.right = right
		self.stopped = False
		self.count = 0
		self._name = ""
		self._at = 0
		self._shown = False

	def begin(self, name):
		self._name = name
		self._at = self.left.i
		self._shown = False

	def stop(self, why):
		if self.stopped:
			return
		self.stopped = True
		self._ensure_header()
		print(f"stopped: {self._name}::{why}")

	def _ensure_header(self):
		if self._shown:
			return
		self._shown = True
		print(f"{self._name} @{self._at}")

	def emit(self, field, left, right, fmt=str):
		if left == right or self.stopped:
			return
		shown_left = fmt(left)
		shown_right = fmt(right)
		if shown_left == shown_right:
			shown_left += f" ({left})"
			shown_right += f" ({right})"
		self._ensure_header()
		if "::" in field:
			print(f"{self._name}: {field}: {shown_left} vs {shown_right}")
		else:
			print(f"{self._name}::{field}: {shown_left} vs {shown_right}")
		self.count += 1

	def u8(self, field, fmt=str):
		return self._both(field, Cursor.u8, fmt)

	def u32(self, field, fmt=str):
		return self._both(field, Cursor.u32, fmt)

	def u64(self, field, fmt=str):
		return self._both(field, Cursor.u64, fmt)

	def i32(self, field):
		return self._both(field, Cursor.i32, str)

	def boolean(self, field):
		return self.u8(field, fmt_bool)

	def f32(self, field):
		return self.u32(field, fmt_f32)

	def f64(self, field):
		return self.u64(field, fmt_f64)

	def ref(self, field):
		return self.u32(field, fmt_ref)

	def vec2f(self, field):
		return self._vec(field, Cursor.u32, fmt_f32)

	def vec2i(self, field):
		return self._vec(field, Cursor.i32, str)

	def string(self, field):
		if self.stopped:
			return ""
		left = self._string(self.left)
		right = self._string(self.right)
		self.emit(field, left, right)
		return left

	def size(self, field):
		"""A u32 count. A mismatch ends the comparison."""
		return self._equal(field, Cursor.u32, str)

	def equal_u8(self, field):
		"""A u8 count. A mismatch ends the comparison."""
		return self._equal(field, Cursor.u8, str)

	def marker(self, field):
		"""A boolean that selects whether more bytes follow. A mismatch ends the comparison."""
		if self.stopped:
			return False
		left = self.left.u8()
		right = self.right.u8()
		self.emit(field, left, right, fmt_bool)
		if left != right:
			self.stop(f"{field} differs")
			return False
		return left != 0

	def _equal(self, field, read, fmt):
		if self.stopped:
			return 0
		left = read(self.left)
		right = read(self.right)
		self.emit(field, left, right, fmt)
		if left != right:
			self.stop(f"{field} differs")
			return 0
		return left

	def _both(self, field, read, fmt):
		if self.stopped:
			return 0
		left = read(self.left)
		right = read(self.right)
		self.emit(field, left, right, fmt)
		return left

	def _vec(self, field, read, fmt_part):
		if self.stopped:
			return (0, 0)
		left = (read(self.left), read(self.left))
		right = (read(self.right), read(self.right))
		self.emit(field, left, right, lambda value: fmt_vec2(fmt_part, value))
		return left

	def _string(self, cursor):
		length = cursor.u32()
		return cursor.raw(length).decode("utf-8", "replace")


def compare_anim(diff, field):
	if diff.stopped:
		return
	diff.u32(f"{field}::_index")
	diff.u32(f"{field}::_totalDelay")


def compare_anims(diff, field):
	count = diff.size(f"{field}.size")
	for index in range(count):
		compare_anim(diff, f"{field}[{index}]")


def compare_opt_anim(diff, field):
	if diff.marker(f"{field}.has_value"):
		compare_anim(diff, field)


def compare_anim_grid(diff, field):
	rows = diff.size(f"{field}.size")
	for row in range(rows):
		compare_anims(diff, f"{field}[{row}]")


def compare_string_map(diff, field):
	count = diff.size(f"{field}.size")
	for index in range(count):
		diff.string(f"{field}[{index}].key")
		diff.u32(f"{field}[{index}].value")


def compare_nested_map(diff, field):
	count = diff.size(f"{field}.size")
	for index in range(count):
		diff.string(f"{field}[{index}].key")
		compare_string_map(diff, f"{field}[{index}]")


def compare_refs(diff, field):
	count = diff.size(f"{field}.size")
	for index in range(count):
		diff.ref(f"{field}[{index}]")


def compare_order(diff, field):
	if diff.stopped:
		return
	left = diff.left.u8()
	right = diff.right.u8()
	diff.emit(f"{field}.id", left, right, lambda value: ORDER_NAMES[value] if value < len(ORDER_NAMES) else str(value))
	if left != right:
		diff.stop(f"{field} kind differs")
		return
	name = ORDER_NAMES[left] if left < len(ORDER_NAMES) else str(left)
	prefix = f"{field}::{name}"
	if left in (1, 0):
		diff.f32(f"{prefix}::angle")
	elif left == 2:
		diff.vec2i(f"{prefix}::destination")
		diff.u8(f"{prefix}::reason")
		diff.ref(f"{prefix}::ignore")
		diff.boolean(f"{prefix}::force")
	elif left == 5:
		diff.vec2i(f"{prefix}::destination")
		diff.u8(f"{prefix}::reason")
		diff.boolean(f"{prefix}::force")
	elif left == 7:
		diff.ref(f"{prefix}::target")
	elif left == 8:
		diff.u8(f"{prefix}::fail")
		diff.vec2i(f"{prefix}::destination")
	elif left == 9:
		diff.ref(f"{prefix}::target")
		diff.u32(f"{prefix}::maxShots")
		diff.boolean(f"{prefix}::automatic")
		diff.boolean(f"{prefix}::force")
	elif left == 10:
		diff.vec2f(f"{prefix}::target")
		diff.u32(f"{prefix}::maxShots")
		diff.boolean(f"{prefix}::automatic")
		diff.boolean(f"{prefix}::force")
	elif left == 12:
		diff.ref(f"{prefix}::target")
		diff.vec2f(f"{prefix}::destination")
	elif left == 13:
		reasons = diff.size(f"{prefix}::targets.size")
		for index in range(reasons):
			diff.u8(f"{prefix}::targets[{index}]")
		diff.f64(f"{prefix}::dist")
		if diff.marker(f"{prefix}::other"):
			compare_order(diff, f"{prefix}::other")
	elif left == 15:
		objects = diff.size(f"{prefix}::objects.size")
		for index in range(objects):
			diff.string(f"{prefix}::objects[{index}]")
		diff.string(f"{prefix}::queue")
		diff.vec2i(f"{prefix}::destination")
		diff.ref(f"{prefix}::state")
	elif left == 17:
		diff.u32(f"{prefix}::duration")
	elif left == 19:
		diff.string(f"{prefix}::queue")
	elif left == 16:
		diff.stop(f"{prefix} cannot be saved")


def compare_orders(diff, field):
	count = diff.size(f"{field}.size")
	for index in range(count):
		compare_order(diff, f"{field}[{index}]")


def compare_object_body(diff, kind, label):
	diff.begin(label)
	diff.ref("GameObject::map")
	diff.vec2f("GameObject::_position")
	diff.vec2i("GameObject::_gridPos")
	diff.vec2i("GameObject::_occupiedTile")
	diff.u8("GameObject::_currentTilePosition")
	diff.boolean("GameObject::_tileReserved")
	diff.boolean("GameObject::_initGrid")
	diff.boolean("GameObject::_registered")
	diff.u32("GameObject::_hp")
	diff.u32("GameObject::_decayTarget")
	diff.f32("GameObject::_alpha")
	diff.f32("GameObject::animationState.health")
	diff.f32("GameObject::_facingAngle")
	diff.i32("GameObject::_altitude")
	for name in (
		"_spawnDelay", "_energy", "_energyGainTimer", "_stealthCostTimer", "_recloakTimer",
		"_stealthFrame", "_stealthFrameTimer",
	):
		diff.u32(f"GameObject::{name}")
	diff.u8("GameObject::_stealthState")
	for name in ("_stealthActive", "_stealthFlickerUncloak", "_stealthReverse", "_recloakPending"):
		diff.boolean(f"GameObject::{name}")
	for name in ("_asideCooldown", "_autoAcquireTimer", "_decayTimer", "_idleTimer", "_currentIdle", "_repairTimer", "_sellTimer", "_crouchTimer"):
		diff.u32(f"GameObject::{name}")
	diff.vec2i("GameObject::_cachedDest")
	diff.f64("GameObject::_cachedDist")
	diff.f64("GameObject::_pickupDistMin")
	diff.u32("GameObject::_takeControlTime")
	diff.u32("GameObject::_timeDecOnAtk")
	diff.ref("GameObject::owner")
	diff.ref("GameObject::_originalOwner")
	diff.ref("GameObject::_pickup")
	diff.ref("GameObject::_lastResourceDump")
	diff.i32("GameObject::_deathAnim")
	diff.u8("GameObject::_pickupBind")
	for name in (
		"_animFinished", "_built", "_disposable", "_dumpStart", "_dumpStop", "_dumping",
		"_firstEvent", "_firstIEvent", "_firstREvent", "_harvesting", "_isPrimary",
		"_moving", "_pathCached", "_producing", "_produced", "_repairing", "_shooting",
		"_sold", "_solid",
	):
		diff.boolean(f"GameObject::{name}")
	for index in range(16):
		diff.u32(f"GameObject::_gpTimerU[{index}]")
	for index in range(8):
		diff.i32(f"GameObject::_gpTimerI[{index}]")
	for index in range(4):
		diff.f32(f"GameObject::_gpTimerF[{index}]")
	points = diff.size("GameObject::_pathCache.size")
	for index in range(points):
		diff.vec2i(f"GameObject::_pathCache[{index}]")
	revealers = diff.size("GameObject::_nearRevealers.size")
	for index in range(revealers):
		diff.u32(f"GameObject::_nearRevealers[{index}]")
	teams = diff.size("GameObject::_revealedToTeams.size")
	for index in range(teams):
		diff.u32(f"GameObject::_revealedToTeams[{index}]")
	lots = diff.size("GameObject::_lots.size")
	for index in range(lots):
		compare_string_map(diff, f"GameObject::_lots[{index}]")
	compare_orders(diff, "GameObject::_orderQueue")
	if diff.marker("GameObject::_idleOrder"):
		compare_order(diff, "GameObject::_idleOrder")
	for side in range(8):
		compare_refs(diff, f"GameObject::_connections[{side}]")
	barrels = diff.size("GameObject::_barrels.size")
	for index in range(barrels):
		diff.u32(f"GameObject::_barrels[{index}].shootTimer")
	turrets = diff.size("GameObject::_turrets.size")
	for index in range(turrets):
		prefix = f"GameObject::_turrets[{index}]"
		diff.f32(f"{prefix}.angle")
		diff.f32(f"{prefix}.targetAngle")
		diff.u32(f"{prefix}.shotTimer")
		diff.u32(f"{prefix}.recoilTimer")
		diff.boolean(f"{prefix}.fast")
		compare_anims(diff, f"{prefix}.anims")
	diff.ref("GameObject::linkParent")
	compare_refs(diff, "GameObject::linkChildren")
	compare_anim_grid(diff, "GameObject::_anims")
	for name in ("_moveAnim", "_fireAnim", "_crouchAnim", "_crawlAnim", "_crawlFireAnim", "_idleAnims", "_harvestAnims"):
		compare_anims(diff, f"GameObject::{name}")
	for name in ("_sellAnim", "_repairAnim", "_buildAnim", "_producingAnim", "_producedAnim"):
		compare_opt_anim(diff, f"GameObject::{name}")
	if diff.marker("GameObject::_crushAnim"):
		compare_opt_anim(diff, "GameObject::_crushAnim")
	deaths = diff.size("GameObject::_deathAnims.size")
	for index in range(deaths):
		compare_opt_anim(diff, f"GameObject::_deathAnims[{index}]")
	if diff.marker("GameObject::_dump"):
		for name in ("during", "start", "stop"):
			compare_anim(diff, f"GameObject::_dump.{name}")
	if kind == 1:
		diff.string("ObjectSpawner::_name")
		compare_orders(diff, "ObjectSpawner::_initOrders")
	elif kind != 0:
		diff.stop(f"unknown object kind {kind}")


def compare_queue_entry(diff, field):
	diff.string(f"{field}.name")
	compare_string_map(diff, f"{field}.spent")
	diff.f32(f"{field}.buildTime")
	diff.f32(f"{field}.buildProgress")
	diff.u32(f"{field}.limit")
	diff.boolean(f"{field}.unlocked")
	diff.boolean(f"{field}.buildable")
	diff.boolean(f"{field}.paused")


def compare_player(diff, index):
	diff.begin(f"player[{index}]")
	for name in ("_lost", "_won", "_surrendered", "debugUnlock", "state.hasRadar"):
		diff.boolean(f"Player::{name}")
	diff.u32("Player::state.consumedPower")
	diff.u32("Player::state.producedPower")
	for name in ("money", "systemMoney", "totalStorage", "elementsOwned"):
		compare_string_map(diff, f"Player::state.{name}")
	compare_refs(diff, "Player::state.myObjects")
	compare_refs(diff, "Player::state.radars")
	buildings = diff.size("Player::state.queueBuildings.size")
	for entry in range(buildings):
		diff.string(f"Player::state.queueBuildings[{entry}].key")
		compare_refs(diff, f"Player::state.queueBuildings[{entry}]")
	primaries = diff.size("Player::state.primaryBuildings.size")
	for entry in range(primaries):
		diff.string(f"Player::state.primaryBuildings[{entry}].key")
		diff.ref(f"Player::state.primaryBuildings[{entry}]")
	queues = diff.size("Player::state.buildQueues.size")
	for entry in range(queues):
		diff.string(f"Player::state.buildQueues[{entry}].key")
		diff.string(f"Player::state.buildQueues[{entry}].elementId")
	named = diff.size("Player::state.queues.size")
	for entry in range(named):
		prefix = f"Player::state.queues[{entry}]"
		diff.string(f"{prefix}.key")
		diff.u32(f"{prefix}.providers")
		diff.u32(f"{prefix}.timer")
		diff.u32(f"{prefix}.nb")
		diff.boolean(f"{prefix}.busy")
		diff.boolean(f"{prefix}.checkingMenu")
		compare_string_map(diff, f"{prefix}.stock")
		compare_string_map(diff, f"{prefix}.basket")
		compare_nested_map(diff, f"{prefix}.prices")
		items = diff.size(f"{prefix}.entries.size")
		for item in range(items):
			compare_queue_entry(diff, f"{prefix}.entries[{item}]")


def compare_projectile(diff, index):
	diff.begin(f"projectile[{index}]")
	diff.ref("Projectile::weapon")
	diff.ref("Projectile::parent")
	diff.ref("Projectile::_target")
	diff.ref("Projectile::_owner")
	diff.u32("Projectile::_ownerIndex")
	diff.vec2f("Projectile::_position")
	diff.vec2f("Projectile::_startPos")
	diff.vec2f("Projectile::_targetPos")
	for name in ("_trailInterval", "_trailTimer", "_damageRamp", "_rampDelay", "_rampTimer", "_damage", "_range", "_bounce"):
		diff.u32(f"Projectile::{name}")
	for name in ("_velocity", "_gravity", "_height", "_speed"):
		diff.f32(f"Projectile::{name}")
	for name in ("_hitTravel", "_homing", "_arc", "_shadow", "_falling", "_blockedByWall", "_disposable"):
		diff.boolean(f"Projectile::{name}")
	compare_anims(diff, "Projectile::_anims")


def compare_effect(diff, field):
	diff.u32(f"{field}::template")
	diff.u32(f"{field}::owner")
	diff.vec2f(f"{field}::_position")
	diff.vec2f(f"{field}::_speed")
	for name in ("_delay", "_totalDelay", "_index", "_repeatFor", "_played"):
		diff.u32(f"{field}::{name}")
	diff.boolean(f"{field}::_repeating")
	diff.f32(f"{field}::_opacity")
	diff.i32(f"{field}::_layer")


def compare_blob(diff, blob_left, blob_right):
	diff.left = Cursor(blob_left, "left")
	diff.right = Cursor(blob_right, "right")
	diff.begin("GameManager")
	version = diff.equal_u8("version")
	if diff.stopped:
		return
	if version != STATE_VERSION:
		diff.stop(f"unsupported state version {version}")
		return
	diff.u64("_tick")
	diff.u32("_lastObjectId")
	diff.boolean("finished")
	diff.u32("_shake.time")
	diff.u32("_shake.power")
	diff.u32("_shake.interval")
	diff.boolean("_shake.freezeTime")
	diff.u32("_shakeTimer")
	diff.u32("rng.seed")
	diff.u32("rng.invoke_count")
	cells = diff.size("grid.size")
	for index in range(cells):
		diff.u32(f"grid[{index}]")
	states = diff.size("mapStates.size")
	for index in range(states):
		owned = diff.size(f"mapState[{index}].size")
		for cell in range(owned):
			diff.u32(f"mapState[{index}][{cell}]")
	objects = diff.size("objects.size")
	headers = []
	for index in range(objects):
		if diff.stopped:
			return
		label = f"object[{index}]"
		diff.begin(label)
		diff.u32("index")
		kind_left = diff.left.u8()
		kind_right = diff.right.u8()
		diff.emit("kind", kind_left, kind_right)
		if kind_left != kind_right:
			diff.stop("kind differs")
			return
		diff.u32("owner")
		template = 0
		if kind_left == 0:
			template = diff.u32("templateId")
		headers.append((kind_left, template))
	for index, (kind, _) in enumerate(headers):
		compare_object_body(diff, kind, f"object[{index}]")
		if diff.stopped:
			return
	players = diff.size("players.size")
	for index in range(players):
		compare_player(diff, index)
		if diff.stopped:
			return
	projectiles = diff.size("projectiles.size")
	for index in range(projectiles):
		compare_projectile(diff, index)
		if diff.stopped:
			return
	layers = diff.equal_u8("effects.size")
	for layer in range(layers):
		count = diff.size(f"effects[{layer}].size")
		for index in range(count):
			diff.begin(f"effect[{layer}][{index}]")
			compare_effect(diff, "Effect")
			if diff.stopped:
				return
	if diff.stopped:
		return
	if diff.left.i != len(diff.left.data) or diff.right.i != len(diff.right.data):
		diff.begin("trailing")
		diff.emit("bytes", len(diff.left.data) - diff.left.i, len(diff.right.data) - diff.right.i)


def load_color(diff, prefix):
	"""Color is three u16 and one u8."""
	if diff.stopped:
		return
	left = (diff.left.raw(2), diff.left.raw(2), diff.left.raw(2), diff.left.u8())
	right = (diff.right.raw(2), diff.right.raw(2), diff.right.raw(2), diff.right.u8())
	decoded_left = tuple(struct.unpack("<H", part)[0] for part in left[:3]) + (left[3],)
	decoded_right = tuple(struct.unpack("<H", part)[0] for part in right[:3]) + (right[3],)
	diff.emit(f"{prefix}.color", decoded_left, decoded_right, lambda value: f"({value[0]}, {value[1]}, {value[2]}, {value[3]})")


def compare_files(left_bytes, right_bytes):
	diff = Diff(Cursor(left_bytes, "left"), Cursor(right_bytes, "right"))
	diff.begin("SaveState")
	magic_left = diff.left.u32()
	magic_right = diff.right.u32()
	diff.emit("magic", magic_left, magic_right, lambda value: f"0x{value:08X}")
	if magic_left != MAGIC or magic_right != MAGIC:
		diff.stop("not a MixRTS state")
		return diff
	version_left = diff.left.u32()
	version_right = diff.right.u32()
	diff.emit("version", version_left, version_right)
	if version_left != version_right:
		diff.stop("version differs")
		return diff
	if version_left != VERSION:
		diff.stop(f"unsupported file version {version_left}")
		return diff
	diff.u32("seed")
	diff.string("map")
	diff.f32("speed")
	diff.boolean("shortGame")
	diff.boolean("randomSpawn")
	players = diff.size("players.size")
	for index in range(players):
		if diff.stopped:
			return diff
		prefix = f"players[{index}]"
		diff.string(f"{prefix}.faction")
		diff.u32(f"{prefix}.factionCrc", lambda value: f"0x{value:08X}")
		diff.vec2f(f"{prefix}.spawn")
		load_color(diff, prefix)
		diff.u8(f"{prefix}.team")
		diff.boolean(f"{prefix}.control")
	if diff.stopped:
		return diff
	diff.u32("mapCrc", lambda value: f"0x{value:08X}")
	diff.vec2f("camera")
	diff.f32("zoom")
	diff.u64("checksum", lambda value: f"0x{value:016X}")
	blob_size_left = diff.left.u64()
	blob_size_right = diff.right.u64()
	diff.emit("snapshot.size", blob_size_left, blob_size_right)
	blob_left = diff.left.raw(blob_size_left)
	blob_right = diff.right.raw(blob_size_right)
	if diff.left.i != len(diff.left.data) or diff.right.i != len(diff.right.data):
		diff.begin("SaveState")
		diff.emit(
			"trailing",
			len(diff.left.data) - diff.left.i,
			len(diff.right.data) - diff.right.i,
		)
	compare_blob(diff, blob_left, blob_right)
	return diff


def main(argv):
	parser = argparse.ArgumentParser(description="Compare two MixRTS .state files.")
	parser.add_argument("left", help="path to the first .state file")
	parser.add_argument("right", help="path to the second .state file")
	args = parser.parse_args(argv)
	try:
		with open(args.left, "rb") as stream:
			left = stream.read()
		with open(args.right, "rb") as stream:
			right = stream.read()
		diff = compare_files(left, right)
	except (OSError, StateError, struct.error) as error:
		print(f"error: {error}", file=sys.stderr)
		return 2
	if diff.stopped and diff.count == 0:
		return 2
	if diff.count == 0 and not diff.stopped:
		print("No differences")
		return 0
	print(f"{diff.count} difference(s)")
	return 1


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
