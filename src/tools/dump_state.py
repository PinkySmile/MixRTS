#!/usr/bin/env python3
"""Dump a MixRTS .state file as text.

The default output is a short summary: tick, checksum, RNG, and object counts.
Use --object, --index, or --projectile to print one saved record. Use --refs
to list every saved pointer that names an object index. Use --nonfinite to
list NaN and infinity values.

Object pointers in the file are GameObject::index values, not slots in the
saved object list. --object selects a slot. --index and --refs select an index.

Pairwise comparison of two files is src/tools/diff_state.py.
"""

import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import diff_state as ds


class Reader:
	def __init__(self, data, label):
		self.cursor = ds.Cursor(data, label)
		self.label = label

	def u8(self):
		return self.cursor.u8()

	def u32(self):
		return self.cursor.u32()

	def u64(self):
		return self.cursor.u64()

	def i32(self):
		return self.cursor.i32()

	def boolean(self):
		return self.u8() != 0

	def f32_bits(self):
		return self.u32()

	def f64_bits(self):
		return self.u64()

	def string(self):
		length = self.u32()
		return self.cursor.raw(length).decode("utf-8", "replace")

	def raw(self, size):
		return self.cursor.raw(size)

	@property
	def i(self):
		return self.cursor.i

	@property
	def data(self):
		return self.cursor.data


def f32_value(bits):
	return struct.unpack("<f", struct.pack("<I", bits & 0xFFFFFFFF))[0]


def f64_value(bits):
	return struct.unpack("<d", struct.pack("<Q", bits & 0xFFFFFFFFFFFFFFFF))[0]


def fmt_f32(bits):
	return f"{ds.fmt_f32(bits)} (0x{bits & 0xFFFFFFFF:08X})"


def fmt_f64(bits):
	return f"{ds.fmt_f64(bits)} (0x{bits & 0xFFFFFFFFFFFFFFFF:016X})"


def fmt_ref(value):
	return ds.fmt_ref(value)


def fmt_bool(value):
	return "true" if value else "false"


def fmt_vec2f(value):
	return f"({fmt_f32(value[0])}, {fmt_f32(value[1])})"


def fmt_vec2i(value):
	return f"({value[0]}, {value[1]})"


def read_anim(reader):
	return {
		"index": reader.u32(),
		"totalDelay": reader.u32(),
	}


def read_anims(reader):
	return [read_anim(reader) for _ in range(reader.u32())]


def read_opt_anim(reader):
	if not reader.boolean():
		return None
	return read_anim(reader)


def read_anim_grid(reader):
	return [read_anims(reader) for _ in range(reader.u32())]


def read_string_map(reader):
	items = []
	for _ in range(reader.u32()):
		items.append((reader.string(), reader.u32()))
	return items


def read_nested_map(reader):
	items = []
	for _ in range(reader.u32()):
		items.append((reader.string(), read_string_map(reader)))
	return items


def read_refs(reader):
	return [reader.u32() for _ in range(reader.u32())]


def read_order(reader):
	kind = reader.u8()
	name = ds.ORDER_NAMES[kind] if kind < len(ds.ORDER_NAMES) else str(kind)
	order = {"kind": kind, "name": name}
	if kind in (0, 1):
		order["angle"] = reader.f32_bits()
	elif kind == 2:
		order["destination"] = (reader.i32(), reader.i32())
		order["reason"] = reader.u8()
		order["ignore"] = reader.u32()
		order["force"] = reader.boolean()
	elif kind == 5:
		order["destination"] = (reader.i32(), reader.i32())
		order["reason"] = reader.u8()
		order["force"] = reader.boolean()
	elif kind == 7:
		order["target"] = reader.u32()
	elif kind == 8:
		order["fail"] = reader.u8()
		order["destination"] = (reader.i32(), reader.i32())
	elif kind == 9:
		order["target"] = reader.u32()
		order["maxShots"] = reader.u32()
		order["automatic"] = reader.boolean()
		order["force"] = reader.boolean()
	elif kind == 10:
		order["target"] = (reader.f32_bits(), reader.f32_bits())
		order["maxShots"] = reader.u32()
		order["automatic"] = reader.boolean()
		order["force"] = reader.boolean()
	elif kind == 12:
		order["target"] = reader.u32()
		order["destination"] = (reader.f32_bits(), reader.f32_bits())
	elif kind == 13:
		order["targets"] = [reader.u8() for _ in range(reader.u32())]
		order["dist"] = reader.f64_bits()
		if reader.boolean():
			order["other"] = read_order(reader)
	elif kind == 15:
		order["objects"] = [reader.string() for _ in range(reader.u32())]
		order["queue"] = reader.string()
		order["destination"] = (reader.i32(), reader.i32())
		order["state"] = reader.u32()
	elif kind == 17:
		order["duration"] = reader.u32()
	elif kind == 19:
		order["queue"] = reader.string()
	elif kind == 16:
		raise ds.StateError(f"{reader.label}: ExecCb orders cannot be saved")
	return order


def read_orders(reader):
	return [read_order(reader) for _ in range(reader.u32())]


def read_object_body(reader, kind):
	body = {
		"map": reader.u32(),
		"position": (reader.f32_bits(), reader.f32_bits()),
		"gridPos": (reader.i32(), reader.i32()),
		"occupiedTile": (reader.i32(), reader.i32()),
		"currentTilePosition": reader.u8(),
		"tileReserved": reader.boolean(),
		"initGrid": reader.boolean(),
		"registered": reader.boolean(),
		"hp": reader.u32(),
		"decayTarget": reader.u32(),
		"alpha": reader.f32_bits(),
		"animationHealth": reader.f32_bits(),
		"facingAngle": reader.f32_bits(),
		"altitude": reader.i32(),
	}
	for name in (
		"spawnDelay", "energy", "energyGainTimer", "stealthCostTimer", "recloakTimer",
		"stealthFrame", "stealthFrameTimer",
	):
		body[name] = reader.u32()
	body["stealthState"] = reader.u8()
	for name in ("stealthActive", "stealthFlickerUncloak", "stealthReverse", "recloakPending"):
		body[name] = reader.boolean()
	for name in (
		"asideCooldown", "autoAcquireTimer", "decayTimer", "idleTimer", "currentIdle",
		"repairTimer", "sellTimer", "crouchTimer",
	):
		body[name] = reader.u32()
	body["cachedDest"] = (reader.i32(), reader.i32())
	body["cachedDist"] = reader.f64_bits()
	body["pickupDistMin"] = reader.f64_bits()
	body["takeControlTime"] = reader.u32()
	body["timeDecOnAtk"] = reader.u32()
	body["owner"] = reader.u32()
	body["originalOwner"] = reader.u32()
	body["pickup"] = reader.u32()
	body["lastResourceDump"] = reader.u32()
	body["deathAnim"] = reader.i32()
	body["pickupBind"] = reader.u8()
	for name in (
		"animFinished", "built", "disposable", "dumpStart", "dumpStop", "dumping",
		"firstEvent", "firstIEvent", "firstREvent", "harvesting", "isPrimary",
		"moving", "pathCached", "producing", "produced", "repairing", "shooting",
		"sold", "solid",
	):
		body[name] = reader.boolean()
	body["gpTimerU"] = [reader.u32() for _ in range(16)]
	body["gpTimerI"] = [reader.i32() for _ in range(8)]
	body["gpTimerF"] = [reader.f32_bits() for _ in range(4)]
	body["pathCache"] = [(reader.i32(), reader.i32()) for _ in range(reader.u32())]
	body["nearRevealers"] = [reader.u32() for _ in range(reader.u32())]
	body["revealedToTeams"] = [reader.u32() for _ in range(reader.u32())]
	body["lots"] = [read_string_map(reader) for _ in range(reader.u32())]
	body["orderQueue"] = read_orders(reader)
	body["idleOrder"] = read_order(reader) if reader.boolean() else None
	body["connections"] = [read_refs(reader) for _ in range(8)]
	body["barrels"] = [reader.u32() for _ in range(reader.u32())]
	turrets = []
	for _ in range(reader.u32()):
		turrets.append({
			"angle": reader.f32_bits(),
			"targetAngle": reader.f32_bits(),
			"shotTimer": reader.u32(),
			"recoilTimer": reader.u32(),
			"fast": reader.boolean(),
			"anims": read_anims(reader),
		})
	body["turrets"] = turrets
	body["linkParent"] = reader.u32()
	body["linkChildren"] = read_refs(reader)
	body["anims"] = read_anim_grid(reader)
	for name in ("moveAnim", "fireAnim", "crouchAnim", "crawlAnim", "crawlFireAnim", "idleAnims", "harvestAnims"):
		body[name] = read_anims(reader)
	for name in ("sellAnim", "repairAnim", "buildAnim", "producingAnim", "producedAnim"):
		body[name] = read_opt_anim(reader)
	body["crushAnim"] = read_opt_anim(reader) if reader.boolean() else None
	body["deathAnims"] = [read_opt_anim(reader) for _ in range(reader.u32())]
	if reader.boolean():
		body["dump"] = {
			"during": read_anim(reader),
			"start": read_anim(reader),
			"stop": read_anim(reader),
		}
	else:
		body["dump"] = None
	if kind == 1:
		body["spawnerName"] = reader.string()
		body["initOrders"] = read_orders(reader)
	elif kind != 0:
		raise ds.StateError(f"{reader.label}: unknown object kind {kind}")
	return body


def read_queue_entry(reader):
	return {
		"name": reader.string(),
		"spent": read_string_map(reader),
		"buildTime": reader.f32_bits(),
		"buildProgress": reader.f32_bits(),
		"limit": reader.u32(),
		"unlocked": reader.boolean(),
		"buildable": reader.boolean(),
		"paused": reader.boolean(),
	}


def read_player(reader):
	player = {}
	for name in ("lost", "won", "surrendered", "debugUnlock", "hasRadar"):
		player[name] = reader.boolean()
	player["consumedPower"] = reader.u32()
	player["producedPower"] = reader.u32()
	for name in ("money", "systemMoney", "totalStorage", "elementsOwned"):
		player[name] = read_string_map(reader)
	player["myObjects"] = read_refs(reader)
	player["radars"] = read_refs(reader)
	queue_buildings = []
	for _ in range(reader.u32()):
		queue_buildings.append((reader.string(), read_refs(reader)))
	player["queueBuildings"] = queue_buildings
	primaries = []
	for _ in range(reader.u32()):
		primaries.append((reader.string(), reader.u32()))
	player["primaryBuildings"] = primaries
	build_queues = []
	for _ in range(reader.u32()):
		build_queues.append((reader.string(), reader.string()))
	player["buildQueues"] = build_queues
	queues = []
	for _ in range(reader.u32()):
		queue = {
			"key": reader.string(),
			"providers": reader.u32(),
			"timer": reader.u32(),
			"nb": reader.u32(),
			"busy": reader.boolean(),
			"checkingMenu": reader.boolean(),
			"stock": read_string_map(reader),
			"basket": read_string_map(reader),
			"prices": read_nested_map(reader),
		}
		queue["entries"] = [read_queue_entry(reader) for _ in range(reader.u32())]
		queues.append(queue)
	player["queues"] = queues
	return player


def read_projectile(reader):
	projectile = {
		"weapon": reader.u32(),
		"parent": reader.u32(),
		"target": reader.u32(),
		"owner": reader.u32(),
		"ownerIndex": reader.u32(),
		"position": (reader.f32_bits(), reader.f32_bits()),
		"startPos": (reader.f32_bits(), reader.f32_bits()),
		"targetPos": (reader.f32_bits(), reader.f32_bits()),
	}
	for name in ("trailInterval", "trailTimer", "damageRamp", "rampDelay", "rampTimer", "damage", "range", "bounce"):
		projectile[name] = reader.u32()
	for name in ("velocity", "gravity", "height", "speed"):
		projectile[name] = reader.f32_bits()
	for name in ("hitTravel", "homing", "arc", "shadow", "falling", "blockedByWall", "disposable"):
		projectile[name] = reader.boolean()
	projectile["anims"] = read_anims(reader)
	return projectile


def read_effect(reader):
	return {
		"template": reader.u32(),
		"owner": reader.u32(),
		"position": (reader.f32_bits(), reader.f32_bits()),
		"speed": (reader.f32_bits(), reader.f32_bits()),
		"delay": reader.u32(),
		"totalDelay": reader.u32(),
		"index": reader.u32(),
		"repeatFor": reader.u32(),
		"played": reader.u32(),
		"repeating": reader.boolean(),
		"opacity": reader.f32_bits(),
		"layer": reader.i32(),
	}


def read_color(reader):
	return (
		struct.unpack("<H", reader.raw(2))[0],
		struct.unpack("<H", reader.raw(2))[0],
		struct.unpack("<H", reader.raw(2))[0],
		reader.u8(),
	)


def load_state(path):
	with open(path, "rb") as stream:
		data = stream.read()
	reader = Reader(data, path)
	if reader.u32() != ds.MAGIC:
		raise ds.StateError(f"{path}: not a MixRTS state")
	version = reader.u32()
	if version != ds.VERSION:
		raise ds.StateError(f"{path}: unsupported file version {version}")
	state = {
		"path": path,
		"seed": reader.u32(),
		"map": reader.string(),
		"speed": reader.f32_bits(),
		"shortGame": reader.boolean(),
		"randomSpawn": reader.boolean(),
		"players": [],
	}
	for _ in range(reader.u32()):
		state["players"].append({
			"faction": reader.string(),
			"factionCrc": reader.u32(),
			"spawn": (reader.f32_bits(), reader.f32_bits()),
			"color": read_color(reader),
			"team": reader.u8(),
			"control": reader.boolean(),
		})
	state["mapCrc"] = reader.u32()
	state["camera"] = (reader.f32_bits(), reader.f32_bits())
	state["zoom"] = reader.f32_bits()
	state["checksum"] = reader.u64()
	blob_size = reader.u64()
	blob = reader.raw(blob_size)
	if reader.i != len(reader.data):
		raise ds.StateError(f"{path}: trailing bytes after the snapshot")
	body = Reader(blob, path + " snapshot")
	state_version = body.u8()
	if state_version != ds.STATE_VERSION:
		raise ds.StateError(f"{path}: unsupported state version {state_version}")
	state["tick"] = body.u64()
	state["lastObjectId"] = body.u32()
	state["finished"] = body.boolean()
	state["shake"] = {
		"time": body.u32(),
		"power": body.u32(),
		"interval": body.u32(),
		"freezeTime": body.boolean(),
	}
	state["shakeTimer"] = body.u32()
	state["rngSeed"] = body.u32()
	state["rngInvoke"] = body.u32()
	state["grid"] = [body.u32() for _ in range(body.u32())]
	state["mapStates"] = []
	for _ in range(body.u32()):
		state["mapStates"].append([body.u32() for _ in range(body.u32())])
	headers = []
	for _ in range(body.u32()):
		header = {
			"index": body.u32(),
			"kind": body.u8(),
			"owner": body.u32(),
			"templateId": None,
		}
		if header["kind"] == 0:
			header["templateId"] = body.u32()
		headers.append(header)
	objects = []
	for slot, header in enumerate(headers):
		obj = dict(header)
		obj["slot"] = slot
		obj.update(read_object_body(body, header["kind"]))
		objects.append(obj)
	state["objects"] = objects
	state["playerStates"] = [read_player(body) for _ in range(body.u32())]
	state["projectiles"] = [read_projectile(body) for _ in range(body.u32())]
	effects = []
	for layer in range(body.u8()):
		for index in range(body.u32()):
			effect = read_effect(body)
			effect["layerIndex"] = layer
			effect["slot"] = index
			effects.append(effect)
	state["effects"] = effects
	if body.i != len(body.data):
		raise ds.StateError(f"{path}: snapshot has {len(body.data) - body.i} unread byte(s)")
	return state


def find_object(state, slot=None, index=None):
	if slot is not None:
		if slot < 0 or slot >= len(state["objects"]):
			raise ds.StateError(f"object slot {slot} is out of range")
		return state["objects"][slot]
	for obj in state["objects"]:
		if obj["index"] == index:
			return obj
	raise ds.StateError(f"no object with index {index}")


def print_summary(state):
	print(f"file: {state['path']}")
	print(f"tick: {state['tick']}")
	print(f"checksum: 0x{state['checksum']:016X}")
	print(f"map: {state['map']}")
	print(f"seed: {state['seed']}")
	print(f"rng: seed {state['rngSeed']} invoke {state['rngInvoke']}")
	print(f"lastObjectId: {state['lastObjectId']}")
	print(f"objects: {len(state['objects'])}")
	print(f"projectiles: {len(state['projectiles'])}")
	print(f"effects: {len(state['effects'])}")
	print(f"players: {len(state['players'])}")
	for index, player in enumerate(state["players"]):
		print(
			f"  players[{index}]: {player['faction']} team {player['team']} "
			f"control {fmt_bool(player['control'])}"
		)


def print_order(order, indent):
	prefix = "\t" * indent
	print(f"{prefix}{order['name']}")
	for key, value in order.items():
		if key in ("kind", "name"):
			continue
		if key == "other":
			print(f"{prefix}\tother:")
			print_order(value, indent + 2)
		elif key in ("angle", "dist", "buildTime", "buildProgress"):
			fmt = fmt_f64 if key == "dist" else fmt_f32
			print(f"{prefix}\t{key}: {fmt(value)}")
		elif key in ("target", "destination") and isinstance(value, tuple) and value and isinstance(value[0], int) and key == "target" and order["kind"] == 10:
			print(f"{prefix}\t{key}: {fmt_vec2f(value)}")
		elif key == "destination" and order["kind"] == 12:
			print(f"{prefix}\t{key}: {fmt_vec2f(value)}")
		elif key in ("ignore", "target", "state") and isinstance(value, int):
			print(f"{prefix}\t{key}: {fmt_ref(value)}")
		elif isinstance(value, bool):
			print(f"{prefix}\t{key}: {fmt_bool(value)}")
		elif isinstance(value, tuple):
			print(f"{prefix}\t{key}: {fmt_vec2i(value)}")
		else:
			print(f"{prefix}\t{key}: {value}")


FLOAT_VEC_FIELDS = {
	"position", "targetPos", "startPos", "spawn", "camera",
}
FLOAT_FIELDS = {
	"alpha", "animationHealth", "facingAngle", "angle", "targetAngle", "opacity",
	"velocity", "gravity", "height", "speed", "zoom", "buildTime", "buildProgress",
}
DOUBLE_FIELDS = {"cachedDist", "pickupDistMin", "dist"}
REF_FIELDS = {
	"map", "owner", "originalOwner", "pickup", "lastResourceDump", "parent",
	"target", "ignore", "state", "linkParent",
}


def print_typed(key, value, indent, float_vec=False):
	prefix = "\t" * indent
	if value is None:
		print(f"{prefix}{key}: null")
	elif isinstance(value, bool):
		print(f"{prefix}{key}: {fmt_bool(value)}")
	elif (float_vec or key in FLOAT_VEC_FIELDS) and isinstance(value, tuple):
		print(f"{prefix}{key}: {fmt_vec2f(value)}")
	elif key in FLOAT_FIELDS and isinstance(value, int):
		print(f"{prefix}{key}: {fmt_f32(value)}")
	elif key in DOUBLE_FIELDS and isinstance(value, int):
		print(f"{prefix}{key}: {fmt_f64(value)}")
	elif key in REF_FIELDS and isinstance(value, int):
		print(f"{prefix}{key}: {fmt_ref(value)}")
	elif isinstance(value, tuple) and len(value) == 2 and all(isinstance(part, int) for part in value):
		print(f"{prefix}{key}: {fmt_vec2i(value)}")
	elif isinstance(value, list):
		print(f"{prefix}{key}: {len(value)}")
		for index, item in enumerate(value):
			print_list_item(index, item, indent + 1)
	elif isinstance(value, dict) and "kind" in value and "name" in value:
		print(f"{prefix}{key}:")
		print_order(value, indent + 1)
	elif isinstance(value, dict):
		print(f"{prefix}{key}:")
		print_record(value, indent + 1)
	else:
		print(f"{prefix}{key}: {value}")


def print_list_item(index, item, indent):
	prefix = "\t" * indent
	if isinstance(item, dict) and "kind" in item and "name" in item:
		print(f"{prefix}[{index}]")
		print_order(item, indent + 1)
	elif isinstance(item, dict):
		print(f"{prefix}[{index}]")
		print_record(item, indent + 1)
	elif isinstance(item, tuple) and len(item) == 2 and isinstance(item[0], str):
		print(f"{prefix}[{index}] {item[0]}: {item[1]}")
	elif isinstance(item, tuple) and len(item) == 2 and all(isinstance(part, int) for part in item):
		print(f"{prefix}[{index}] {fmt_vec2i(item)}")
	elif isinstance(item, list):
		print(f"{prefix}[{index}]")
		for child_index, child in enumerate(item):
			print_list_item(child_index, child, indent + 1)
	else:
		print(f"{prefix}[{index}] {fmt_ref(item) if isinstance(item, int) and item == ds.NULL_REF else item}")


def print_record(record, indent):
	for key, value in record.items():
		if key in ("target", "destination", "speed") and isinstance(value, tuple):
			print_typed(key, value, indent, float_vec=True)
		elif key == "gpTimerF":
			prefix = "\t" * indent
			print(f"{prefix}{key}: {len(value)}")
			for index, bits in enumerate(value):
				print(f"{prefix}\t[{index}] {fmt_f32(bits)}")
		else:
			print_typed(key, value, indent)


def print_object(obj):
	print(f"object slot {obj['slot']} index {obj['index']}")
	print(f"kind: {obj['kind']}")
	print(f"owner: {fmt_ref(obj['owner'])}")
	if obj["templateId"] is not None:
		print(f"templateId: {obj['templateId']}")
	for key, value in obj.items():
		if key in ("slot", "index", "kind", "owner", "templateId"):
			continue
		if key == "position":
			print_typed(key, value, 0, float_vec=True)
		else:
			print_typed(key, value, 0)


def print_projectile(index, projectile):
	print(f"projectile[{index}]")
	print_record(projectile, 1)


def order_refs(order, prefix, found, index):
	for key in ("ignore", "target", "state"):
		if key in order and isinstance(order[key], int) and order[key] == index:
			found.append(f"{prefix}.{key}")
	if "other" in order:
		order_refs(order["other"], prefix + ".other", found, index)


def collect_refs(state, index):
	found = []
	for obj in state["objects"]:
		prefix = f"object[{obj['slot']}] index {obj['index']}"
		for key in ("owner", "originalOwner", "pickup", "lastResourceDump"):
			# owner refs are player indices, not object indices
			if key in ("pickup", "lastResourceDump") and obj[key] == index:
				found.append(f"{prefix}.{key}")
		for order_index, order in enumerate(obj["orderQueue"]):
			order_refs(order, f"{prefix}.orderQueue[{order_index}]", found, index)
		if obj["idleOrder"] is not None:
			order_refs(obj["idleOrder"], f"{prefix}.idleOrder", found, index)
		for side, refs in enumerate(obj["connections"]):
			for ref_index, ref in enumerate(refs):
				if ref == index:
					found.append(f"{prefix}.connections[{side}][{ref_index}]")
		if obj["linkParent"] == index:
			found.append(f"{prefix}.linkParent")
		for ref_index, ref in enumerate(obj["linkChildren"]):
			if ref == index:
				found.append(f"{prefix}.linkChildren[{ref_index}]")
		if obj.get("initOrders"):
			for order_index, order in enumerate(obj["initOrders"]):
				order_refs(order, f"{prefix}.initOrders[{order_index}]", found, index)
	for player_index, player in enumerate(state["playerStates"]):
		prefix = f"player[{player_index}]"
		for key in ("myObjects", "radars"):
			for ref_index, ref in enumerate(player[key]):
				if ref == index:
					found.append(f"{prefix}.{key}[{ref_index}]")
		for key, refs in player["queueBuildings"]:
			for ref_index, ref in enumerate(refs):
				if ref == index:
					found.append(f"{prefix}.queueBuildings[{key}][{ref_index}]")
		for key, ref in player["primaryBuildings"]:
			if ref == index:
				found.append(f"{prefix}.primaryBuildings[{key}]")
	for proj_index, projectile in enumerate(state["projectiles"]):
		prefix = f"projectile[{proj_index}]"
		for key in ("parent", "target", "owner"):
			if projectile[key] == index:
				found.append(f"{prefix}.{key}")
	return found


def collect_nonfinite(state):
	found = []

	def check_f32(bits, path):
		value = f32_value(bits)
		if not math.isfinite(value):
			found.append(f"{path}: {fmt_f32(bits)}")

	def check_f64(bits, path):
		value = f64_value(bits)
		if not math.isfinite(value):
			found.append(f"{path}: {fmt_f64(bits)}")

	def walk(value, path, kind=None):
		if kind == "f32":
			check_f32(value, path)
		elif kind == "f64":
			check_f64(value, path)
		elif kind == "f32vec":
			check_f32(value[0], path + "[0]")
			check_f32(value[1], path + "[1]")
		elif isinstance(value, dict):
			order_kind = value.get("kind")
			for key, child in value.items():
				child_kind = None
				if key in FLOAT_FIELDS and isinstance(child, int):
					child_kind = "f32"
				elif key in DOUBLE_FIELDS and isinstance(child, int):
					child_kind = "f64"
				elif key in FLOAT_VEC_FIELDS or (key == "speed" and isinstance(child, tuple)):
					child_kind = "f32vec"
				elif key == "target" and order_kind == 10 and isinstance(child, tuple):
					child_kind = "f32vec"
				elif key == "destination" and order_kind == 12 and isinstance(child, tuple):
					child_kind = "f32vec"
				elif key == "gpTimerF":
					for index, bits in enumerate(child):
						check_f32(bits, f"{path}.{key}[{index}]")
					continue
				walk(child, f"{path}.{key}", child_kind)
		elif isinstance(value, list):
			for index, child in enumerate(value):
				walk(child, f"{path}[{index}]")

	check_f32(state["speed"], "speed")
	check_f32(state["zoom"], "zoom")
	walk(state["camera"], "camera", "f32vec")
	for index, player in enumerate(state["players"]):
		walk(player["spawn"], f"players[{index}].spawn", "f32vec")
	for obj in state["objects"]:
		walk(obj, f"object[{obj['slot']}]")
	for index, player in enumerate(state["playerStates"]):
		walk(player, f"player[{index}]")
	for index, projectile in enumerate(state["projectiles"]):
		walk(projectile, f"projectile[{index}]")
	for effect in state["effects"]:
		walk(effect, f"effect[{effect['layerIndex']}][{effect['slot']}]")
	return found


def main(argv):
	parser = argparse.ArgumentParser(description="Dump a MixRTS .state file.")
	parser.add_argument("state", help="path to the .state file")
	parser.add_argument("--object", type=int, help="dump one object by slot in the saved list")
	parser.add_argument("--index", type=int, help="dump one object by GameObject index")
	parser.add_argument("--projectile", type=int, help="dump one projectile by slot")
	parser.add_argument("--refs", type=int, help="list saved pointers to this object index")
	parser.add_argument("--nonfinite", action="store_true", help="list NaN and infinity values")
	args = parser.parse_args(argv)
	selected = sum(value is not None for value in (args.object, args.index, args.projectile, args.refs))
	if selected > 1 or (selected and args.nonfinite):
		print("error: choose only one of --object, --index, --projectile, --refs, --nonfinite", file=sys.stderr)
		return 2
	try:
		state = load_state(args.state)
		if args.object is not None:
			print_object(find_object(state, slot=args.object))
		elif args.index is not None:
			print_object(find_object(state, index=args.index))
		elif args.projectile is not None:
			if args.projectile < 0 or args.projectile >= len(state["projectiles"]):
				raise ds.StateError(f"projectile {args.projectile} is out of range")
			print_projectile(args.projectile, state["projectiles"][args.projectile])
		elif args.refs is not None:
			found = collect_refs(state, args.refs)
			if not found:
				print(f"no refs to object index {args.refs}")
			else:
				for line in found:
					print(line)
		elif args.nonfinite:
			found = collect_nonfinite(state)
			if not found:
				print("no non-finite floats")
			else:
				for line in found:
					print(line)
		else:
			print_summary(state)
	except (OSError, ds.StateError, struct.error) as error:
		print(f"error: {error}", file=sys.stderr)
		return 2
	return 0


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
