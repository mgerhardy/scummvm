/* ScummVM - Graphic Adventure Engine
 *
 * ScummVM is the legal property of its developers, whose names
 * are too numerous to list here. Please refer to the COPYRIGHT
 * file distributed with this source distribution.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "common/crc.h"
#include "common/endian.h"
#include "common/memstream.h"
#include "common/serializer.h"
#include "common/textconsole.h"
#include "twine/menu/interface.h"
#include "twine/renderer/screens.h"
#include "twine/resources/resources.h"
#include "twine/scene/animations.h"
#include "twine/scene/extra.h"
#include "twine/scene/gamestate.h"
#include "twine/scene/grid.h"
#include "twine/scene/movements.h"
#include "twine/scene/scene.h"
#include "twine/twine.h"

namespace TwinE {

namespace {

constexpr uint32 kSnapshotTag = MKTAG('T', 'W', 'S', '1');
constexpr uint32 kMaxSnapshotSize = 1024 * 1024;
constexpr uint32 kTargetable = 1U << 24;

void syncPosition(Common::Serializer &s, IVec3 &p) {
	s.syncMultipleLE(p.x, p.y, p.z);
}

void syncRealValue(Common::Serializer &s, RealValue &value) {
	s.syncMultipleLE(value.startValue, value.endValue, value.timeValue, value.memoTicks);
}

template <typename Enum>
void syncEnum(Common::Serializer &s, Enum &value) {
	int16 encoded = static_cast<int16>(value);
	s.syncAsSint16LE(encoded);
	if (s.isLoading()) {
		value = static_cast<Enum>(encoded);
	}
}

struct SavedScene {
	uint32 checksum = 0;
	uint16 actorCount = 0;
	uint16 zoneCount = 0;
	int32 timer = 0;
	uint32 seed = 0;
	int32 previousScene = -1;
	int16 previousAngle = 0;
	HeroBehaviourType previousBehaviour = HeroBehaviourType::kNormal;
	int16 keys = 0;
	int16 magicBall = -1;
	int16 magicBallType = 0;
	int16 magicBallCount = 0;
	int16 penguin = -1;
	int16 follow = 0;
	int16 fallY = 0;
	IVec3 camera;
	int16 ceilingGrid = -1;
	int16 ceilingZone = -1;
	int32 nextAmbiance = 0;
	int16 playedAmbiance = 0;
	TextId choice = TextId::kNone;
	bool lastJoyFlag = true;
	bool climbing = false;
	bool cameraZone = false;
	bool renderGrid = true;
	bool animateTexture = false;
	bool customPalette = false;
	byte palette[Graphics::PALETTE_SIZE]{};
	byte cubeFlags[NUM_SCENES_FLAGS]{};

	void sync(Common::Serializer &s) {
		s.syncMultipleLE(checksum, actorCount, zoneCount, timer, seed, previousScene, previousAngle);
		syncEnum(s, previousBehaviour);
		s.syncMultipleLE(keys, magicBall, magicBallType, magicBallCount, penguin, follow, fallY);
		syncPosition(s, camera);
		s.syncMultipleLE(ceilingGrid, ceilingZone, nextAmbiance, playedAmbiance);
		syncEnum(s, choice);
		s.syncAsByte(lastJoyFlag);
		s.syncAsByte(climbing);
		s.syncAsByte(cameraZone);
		s.syncAsByte(renderGrid);
		s.syncAsByte(animateTexture);
		s.syncAsByte(customPalette);
		if (customPalette) {
			s.syncBytes(palette, sizeof(palette));
		}
		s.syncBytes(cubeFlags, sizeof(cubeFlags));
	}
};

struct ActorRecord {
	int64 offset = 0;
	int64 scriptOffset = 0;
	uint32 flags = 0;
	uint32 workFlags = 0;
	uint16 bonus = 0;
	bool activeBody = false;
	bool brickCausesDamage = false;
	int16 animation = -1;
	int16 poseFrame = -1;
	int32 poseTimer = 0;
	Common::Array<BoneFrame> blendPose;

	void sync(Common::Serializer &s, ActorStruct &actor) {
		s.syncMultipleLE(flags, workFlags, bonus);
		s.syncAsByte(activeBody);
		s.syncAsByte(brickCausesDamage);
		s.syncMultipleLE(animation, poseFrame, poseTimer);
		syncEnum(s, actor._genBody);
		syncEnum(s, actor._genAnim);
		syncEnum(s, actor._nextGenAnim);
		syncEnum(s, actor._ptrAnimAction);
		syncEnum(s, actor._flagAnim);
		syncEnum(s, actor._move);
		ShapeType shape = actor.brickShape();
		syncEnum(s, shape);
		if (s.isLoading()) {
			actor.setCollision(shape);
			if (brickCausesDamage) {
				actor.setBrickCausesDamage();
			}
		}
		syncPosition(s, actor._posObj);
		syncPosition(s, actor._oldPos);
		syncPosition(s, actor._boundingBox.mins);
		syncPosition(s, actor._boundingBox.maxs);
		syncPosition(s, actor._animStep);
		syncRealValue(s, actor.realAngle);
		s.syncMultipleLE(actor._sprite, actor._beta, actor._srot, actor._hitForce, actor._hitBy,
			actor._delayInMillis, actor._cropLeft, actor._cropTop, actor._cropRight, actor._cropBottom,
			actor._followedActor, actor._bonusAmount, actor._talkColor, actor._armor, actor._lifePoint);
		s.syncMultipleLE(actor._offsetTrack, actor._offsetLife, actor._labelTrack, actor._offsetLabelTrack,
			actor._memoLabelTrack, actor._objCol, actor._carryBy, actor._zoneSce, actor._animStepBeta,
			actor._doorWidth, actor._frame, actor._spriteActorRotation, actor._brickSound);
	}

	bool syncBlendPose(Common::Serializer &s) {
		uint16 count = blendPose.size();
		s.syncAsUint16LE(count);
		// At most 560 bones are stored by BodyData.
		if (count > 560 || s.err()) {
			return false;
		}
		blendPose.resize(count);
		for (BoneFrame &bone : blendPose) {
			syncEnum(s, bone.type);
			s.syncMultipleLE(bone.x, bone.y, bone.z);
			if (bone.type > BoneType::TYPE_ZOOM) {
				return false;
			}
		}
		return !s.err();
	}
};

void syncExtra(Common::Serializer &s, ExtraListStruct &extra) {
	s.syncAsSint16LE(extra.sprite);
	if (extra.sprite == -1) {
		return;
	}
	syncPosition(s, extra.pos);
	syncPosition(s, extra.lastPos);
	syncPosition(s, extra.destPos);
	syncRealValue(s, extra.trackActorMove);
	s.syncMultipleLE(extra.type, extra.angle, extra.spawnTime, extra.payload.unknown, extra.strengthOfHit, extra.info1);
}

bool validIndex(int32 index, int32 count) {
	return index >= -1 && index < count;
}

bool validScriptOffset(int32 offset, int32 size) {
	return validIndex(offset, size) || (size == 0 && offset == 0);
}

bool validScript(Common::SeekableReadStream &file, int32 size) {
	return size >= 0 && file.readUint16LE() == size && file.size() - file.pos() >= size && file.skip(size);
}

void writeScript(Common::WriteStream &file, const byte *script, int32 size) {
	file.writeUint16LE(size);
	if (size > 0) {
		file.write(script, size);
	}
}

void readScript(Common::SeekableReadStream &file, byte *script) {
	const uint16 size = file.readUint16LE();
	if (size > 0) {
		file.read(script, size);
	}
}

} // namespace

void GameState::loadLba1Snapshot(Common::SeekableReadStream &file) {
	if (file.size() - file.pos() < 12 || file.readUint32BE() != kSnapshotTag) {
		return;
	}
	const uint32 size = file.readUint32LE();
	const uint32 checksum = file.readUint32LE();
	if (size == 0 || size > kMaxSnapshotSize || size > file.size() - file.pos()) {
		warning("Invalid LBA1 scene snapshot size");
		return;
	}
	_lba1LoadedContext.resize(size);
	if (file.read(_lba1LoadedContext.data(), size) != size ||
		Common::CRC32().crcFast(_lba1LoadedContext.data(), size) != checksum) {
		_lba1LoadedContext.clear();
		warning("Invalid LBA1 scene snapshot checksum");
	}
}

bool GameState::saveLba1Snapshot(Common::WriteStream &file) {
	Scene &scene = *_engine->_scene;
	Grid &grid = *_engine->_grid;
	const Screens &screens = *_engine->_screens;
	SavedScene saved;
	saved.checksum = scene._checksum;
	saved.actorCount = scene._nbObjets;
	saved.zoneCount = scene._sceneNumZones;
	saved.timer = _engine->timerRef;
	saved.seed = _engine->_rnd.getSeed();
	saved.previousScene = scene._oldcube;
	saved.previousAngle = _engine->_actor->_previousHeroAngle;
	saved.previousBehaviour = _engine->_actor->_previousHeroBehaviour;
	saved.keys = _nbLittleKeys;
	saved.magicBall = _magicBall;
	saved.magicBallType = _magicBallType;
	saved.magicBallCount = _magicBallCount;
	saved.penguin = validIndex(scene._mecaPenguinIdx, scene._nbObjets) ? scene._mecaPenguinIdx : -1;
	saved.follow = scene._numObjFollow;
	saved.fallY = scene._startYFalling;
	saved.camera = grid._startCube;
	saved.ceilingGrid = grid._zoneGrm;
	saved.ceilingZone = grid._indexGrm;
	saved.nextAmbiance = scene._timerNextAmbiance;
	saved.playedAmbiance = scene._samplePlayed;
	saved.choice = _gameChoice;
	saved.lastJoyFlag = _engine->_movements->_lastJoyFlag;
	saved.climbing = scene._flagClimbing;
	saved.cameraZone = _engine->_cameraZone;
	saved.renderGrid = scene._flagRenderGrid;
	saved.animateTexture = _engine->_interface->_animateTexture;
	saved.customPalette = screens._flagPalettePcx && screens._palettePcx.size() == Graphics::PALETTE_COUNT;
	if (saved.customPalette) {
		memcpy(saved.palette, screens._palettePcx.data(), sizeof(saved.palette));
	}
	memcpy(saved.cubeFlags, scene._listFlagCube, sizeof(saved.cubeFlags));

	Common::MemoryWriteStreamDynamic data(DisposeAfterUse::YES);
	Common::Serializer s(nullptr, &data);
	saved.sync(s);
	for (int32 i = 0; i < scene._sceneNumZones; ++i) {
		if (scene._sceneZones[i].type == ZoneType::kObject) {
			s.syncAsSint32LE(scene._sceneZones[i].infoData.Bonus.used);
		}
	}
	for (ExtraListStruct &extra : _engine->_extra->_extraList) {
		syncExtra(s, extra);
	}
	for (int32 i = 0; i < scene._nbObjets; ++i) {
		ActorStruct &actor = *scene.getActor(i);
		ActorRecord record;
		record.flags = packFlags(actor._flags);
		record.workFlags = packFlags(actor._workFlags) | (actor._workFlags.bIsTargetable ? kTargetable : 0);
		record.bonus = packFlags(actor._bonusParameter);
		record.activeBody = actor._body >= 0;
		record.brickCausesDamage = actor.brickCausesDamage();
		record.animation = actor._anim;
		if (record.activeBody && !actor._flags.bSprite3D && actor._anim >= 0 && actor._entityDataPtr) {
			const auto &timer = actor._entityDataPtr->getBody(actor._body)._animTimerData;
			const AnimData &anim = _engine->_resources->_animData[actor._anim];
			record.poseTimer = timer.time;
			for (uint frame = 0; frame < anim.getNbFramesAnim(); ++frame) {
				if (anim.getKeyframe(frame) == timer.ptr) {
					record.poseFrame = frame;
					break;
				}
			}
			if (record.poseFrame == -1 && timer.ptr) {
				record.blendPose = timer.ptr->boneframes;
			}
		}
		record.sync(s, actor);
		if (!record.syncBlendPose(s)) {
			return false;
		}
		// Track waits and one-shot life instructions modify these buffers in place.
		writeScript(data, actor._ptrTrack, actor._moveScriptSize);
		writeScript(data, actor._lifeScript, actor._lifeScriptSize);
	}

	if (data.err() || data.size() > kMaxSnapshotSize) {
		return false;
	}
	file.writeUint32BE(kSnapshotTag);
	file.writeUint32LE(data.size());
	file.writeUint32LE(Common::CRC32().crcFast(data.getData(), data.size()));
	return file.write(data.getData(), data.size()) == data.size();
}

bool GameState::restoreLba1Scene() {
	if (_lba1LoadedContext.empty()) {
		return false;
	}
	Common::Array<byte> bytes;
	bytes.swap(_lba1LoadedContext);
	Common::MemoryReadStream data(bytes.data(), bytes.size());
	Common::Serializer s(&data, nullptr);
	Scene &scene = *_engine->_scene;
	Grid &grid = *_engine->_grid;
	SavedScene saved;
	saved.sync(s);
	if (s.err() || saved.checksum != scene._checksum || saved.actorCount != scene._nbObjets ||
		saved.zoneCount != scene._sceneNumZones || !validIndex(saved.penguin, saved.actorCount) ||
		saved.follow < 0 || saved.follow >= saved.actorCount || !validIndex(saved.magicBall, EXTRA_MAX_ENTRIES) ||
		!validIndex(saved.ceilingZone, saved.zoneCount) || saved.previousScene < -1 ||
		saved.previousScene >= LBA1SceneId::SceneIdMax || saved.previousBehaviour > HeroBehaviourType::kProtoPack ||
		saved.previousBehaviour < HeroBehaviourType::kNormal) {
		warning("LBA1 snapshot does not match the scene");
		return false;
	}
	int32 zoneState[NUM_MAX_ZONES]{};
	for (uint i = 0; i < saved.zoneCount; ++i) {
		if (scene._sceneZones[i].type == ZoneType::kObject) {
			s.syncAsSint32LE(zoneState[i]);
		}
	}
	ExtraListStruct extras[EXTRA_MAX_ENTRIES];
	for (ExtraListStruct &extra : extras) {
		syncExtra(s, extra);
		if (extra.sprite >= NUM_SPRITES) {
			return false;
		}
	}
	ActorRecord records[NUM_MAX_ACTORS];
	for (uint i = 0; i < saved.actorCount; ++i) {
		ActorRecord &record = records[i];
		const ActorStruct &actor = *scene.getActor(i);
		ActorStruct state;
		record.offset = data.pos();
		record.sync(s, state);
		const bool sprite = (record.flags & 0x400) != 0;
		const bool followsActor = state._move == ControlMode::kFollow || state._move == ControlMode::kSameXZ;
		if (s.err() || !validScriptOffset(state._offsetTrack, actor._moveScriptSize) ||
			!validScriptOffset(state._offsetLife, actor._lifeScriptSize) ||
			!validIndex(state._carryBy, saved.actorCount) ||
			(followsActor && (state._followedActor < 0 || state._followedActor >= saved.actorCount)) ||
			state._move < ControlMode::kNoMove || state._move > ControlMode::kRandom ||
			state._flagAnim < AnimType::kAnimationTypeRepeat || state._flagAnim > AnimType::kAnimationSet ||
			!validIndex(record.animation, NUM_ANIMS) ||
			(sprite && !validIndex(state._sprite, NUM_SPRITES)) ||
			(!sprite && record.activeBody && !actor._entityDataPtr) ||
			!record.syncBlendPose(s)) {
			warning("Invalid actor %u in LBA1 scene snapshot", i);
			return false;
		}
		record.scriptOffset = data.pos();
		if (!validScript(data, actor._moveScriptSize) || !validScript(data, actor._lifeScriptSize)) {
			warning("Invalid scripts for actor %u in LBA1 scene snapshot", i);
			return false;
		}
	}
	if (data.err() || data.pos() != data.size()) {
		return false;
	}

	_engine->timerRef = saved.timer;
	_engine->_rnd.setSeed(saved.seed);
	_engine->_actor->_previousHeroAngle = saved.previousAngle;
	_engine->_actor->_previousHeroBehaviour = saved.previousBehaviour;
	scene._oldcube = saved.previousScene;
	_nbLittleKeys = saved.keys;
	_magicBall = saved.magicBall;
	_magicBallType = saved.magicBallType;
	_magicBallCount = saved.magicBallCount;
	scene._mecaPenguinIdx = saved.penguin;
	scene._numObjFollow = saved.follow;
	scene._startYFalling = saved.fallY;
	scene._timerNextAmbiance = saved.nextAmbiance;
	scene._samplePlayed = saved.playedAmbiance;
	_gameChoice = saved.choice;
	_engine->_movements->_lastJoyFlag = saved.lastJoyFlag;
	scene._flagClimbing = saved.climbing;
	scene._flagRenderGrid = saved.renderGrid;
	_engine->_cameraZone = saved.cameraZone;
	_engine->_interface->_animateTexture = saved.animateTexture;
	if (saved.customPalette) {
		_engine->_screens->_palettePcx = Graphics::Palette(saved.palette, Graphics::PALETTE_COUNT);
		_engine->_screens->_flagPalettePcx = true;
	}
	memcpy(scene._listFlagCube, saved.cubeFlags, sizeof(saved.cubeFlags));
	for (uint i = 0; i < saved.zoneCount; ++i) {
		if (scene._sceneZones[i].type == ZoneType::kObject) {
			scene._sceneZones[i].infoData.Bonus.used = zoneState[i];
		}
	}
	Common::copy(extras, extras + EXTRA_MAX_ENTRIES, _engine->_extra->_extraList);

	for (uint i = 0; i < saved.actorCount; ++i) {
		ActorRecord &record = records[i];
		ActorStruct &actor = *scene.getActor(i);
		data.seek(record.offset);
		record.sync(s, actor);
		actor._flags = {};
		scene.setActorStaticFlags(&actor, record.flags);
		actor._body = -1;
		actor._anim = -1;
		if (record.activeBody) {
			const BoundingBox bounds = actor._boundingBox;
			// Rebuild the model without replaying frame-zero animation actions.
			if (actor._flags.bSprite3D) {
				_engine->_actor->initSprite(actor._sprite, i);
			} else {
				_engine->_actor->initBody(actor._genBody, i);
				if (actor._body >= 0) {
					actor._anim = record.animation;
				}
			}
			actor._boundingBox = bounds;
		}
		unpackFlags(actor._workFlags, record.workFlags);
		actor._workFlags.bIsTargetable = (record.workFlags & kTargetable) != 0;
		unpackFlags(actor._bonusParameter, record.bonus);
		actor._processActor = actor._posObj;
		if (!actor._flags.bSprite3D && actor._anim >= 0 && actor._body >= 0) {
			const AnimData &anim = _engine->_resources->_animData[actor._anim];
			if (anim.getNbFramesAnim() > 0) {
				BodyData &body = actor._entityDataPtr->getBody(actor._body);
				actor._frame = CLIP<int32>(actor._frame, 0, anim.getNbFramesAnim() - 1);
				const int32 pose = record.poseFrame >= 0 && record.poseFrame < (int32)anim.getNbFramesAnim() ?
					record.poseFrame : MAX<int32>(0, actor._frame - 1);
				_engine->_animations->setAnimObjet(pose, anim, body, &body._animTimerData);
				if (!record.blendPose.empty() && record.blendPose.size() == body.getNumBones()) {
					for (uint bone = 0; bone < record.blendPose.size(); ++bone) {
						*body.getBoneState(bone) = record.blendPose[bone];
					}
					_engine->_animations->stockInterAnim(body, &body._animTimerData);
				}
				body._animTimerData.time = record.poseTimer;
			}
		}
		data.seek(record.scriptOffset);
		readScript(data, actor._ptrTrack);
		readScript(data, actor._lifeScript);
	}

	grid._startCube = saved.camera;
	if (saved.ceilingZone >= 0 && scene._sceneZones[saved.ceilingZone].type == ZoneType::kGrid &&
		scene._sceneZones[saved.ceilingZone].num == saved.ceilingGrid && grid.initCellingGrid(saved.ceilingGrid)) {
		grid._zoneGrm = saved.ceilingGrid;
		grid._indexGrm = saved.ceilingZone;
	}
	return true;
}

} // namespace TwinE
