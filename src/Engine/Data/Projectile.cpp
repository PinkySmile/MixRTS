//
// Created by PinkySmile on 15/08/2026.
//

#include <algorithm>
#include <sol/sol.hpp>
#include "ConditionalAnim.hpp"
#include "Animation.hpp"
#include "Weapon.hpp"
#include "Projectile.hpp"
#include "StateContext.hpp"
#include "GameManager.hpp"
#include "Objects/GameObject.hpp"
#include "Player.hpp"
#include "Resources/Game.hpp"

Projectile::Projectile(const GameObject *parent, const Weapon *weapon, Vector2f pos, const GameObject *target, Vector2f targetPos) :
	_parent(parent),
	_target(target),
	_weapon(weapon),
	_position(pos),
	_startPos(pos),
	_targetPos(targetPos)
{
	assert_exp(weapon->getProjectileData());
	const WeaponProjectile &data = *weapon->getProjectileData();

	this->_position.y += data.startY;
	this->_startPos.y += data.startY;
	this->_anims.reserve(data.anims.size());
	for (auto &anim : data.anims) {
		this->_anims.emplace_back(parent, anim);
		if (parent)
			this->_anims.back().setColor(parent->owner->getColor());
	}
	if (parent) {
		this->_ownerIndex = parent->owner->state.index;
		this->_owner = parent->owner;
	}
	this->_blockedByWall = data.blockedByWall;
	this->_homing = data.homing;
	this->_trail = data.trail;
	this->_trailInterval = data.trailInterval;
	this->_speed = data.speed;
	this->_range = data.range;
	this->_damageRamp = data.damageRamp;
	this->_rampDelay = data.rampDelay;
	this->_hitTravel = data.hitTravel;
	this->_arc = data.arc;
	this->_shadow = data.shadow;
	this->_velocity = data.velocity;
	this->_gravity = data.gravity;
	this->_height = data.startY;
	this->_falling = data.falling;
	this->_bounce = data.bounce.first;
	if (this->_bounce != data.bounce.second)
		this->_bounce = random_distrib(game->gameRandom, data.bounce.first, data.bounce.second);

	this->_damage = weapon->getDamage();
	if (data.range && !this->_homing)
		this->_targetPos = pos + (this->_targetPos - pos).normalized() * data.range;
	if (this->_falling) {
		this->_speed *= pos.distance(this->_targetPos);
		this->_targetPos += (this->_targetPos - this->_position) * 100;
	}
}

Projectile::Projectile(const Weapon *weapon, const GameObject *parent) :
	_parent(parent),
	_target(nullptr),
	_weapon(weapon),
	_position(0, 0),
	_startPos(0, 0),
	_targetPos(0, 0)
{
	assert_exp(weapon->getProjectileData());
	const WeaponProjectile &data = *weapon->getProjectileData();

	this->_anims.reserve(data.anims.size());
	for (auto &anim : data.anims) {
		this->_anims.emplace_back(parent, anim);
		if (parent)
			this->_anims.back().setColor(parent->owner->getColor());
	}
	if (parent) {
		this->_ownerIndex = parent->owner->state.index;
		this->_owner = parent->owner;
	}
	this->_blockedByWall = data.blockedByWall;
	this->_homing = data.homing;
	this->_trail = data.trail;
	this->_trailInterval = data.trailInterval;
	this->_speed = data.speed;
	this->_range = data.range;
	this->_damageRamp = data.damageRamp;
	this->_rampDelay = data.rampDelay;
	this->_hitTravel = data.hitTravel;
	this->_arc = data.arc;
	this->_shadow = data.shadow;
	this->_velocity = data.velocity;
	this->_gravity = data.gravity;
	this->_height = data.startY;
	this->_falling = data.falling;
	this->_bounce = data.bounce.first;
	this->_damage = weapon->getDamage();
}

void Projectile::saveState(StateSaveContext &ctx) const
{
	StateWriter &out = ctx.out;

	ctx.obj(this->_target);
	ctx.player(this->_owner);
	out.u32(this->_ownerIndex);
	out.vec2(this->_position);
	out.vec2(this->_startPos);
	out.vec2(this->_targetPos);
	out.u32(this->_trailInterval);
	out.u32(this->_trailTimer);
	out.u32(this->_damageRamp);
	out.u32(this->_rampDelay);
	out.u32(this->_rampTimer);
	out.u32(this->_damage);
	out.u32(this->_range);
	out.u32(this->_bounce);
	out.f32(this->_velocity);
	out.f32(this->_gravity);
	out.f32(this->_height);
	out.f32(this->_speed);
	out.boolean(this->_hitTravel);
	out.boolean(this->_homing);
	out.boolean(this->_arc);
	out.boolean(this->_shadow);
	out.boolean(this->_falling);
	out.boolean(this->_blockedByWall);
	out.boolean(this->_disposable);
	out.size(this->_anims.size());
	for (const ConditionalAnim &anim : this->_anims)
		anim.saveState(out);
}

void Projectile::loadState(StateLoadContext &ctx)
{
	StateReader &in = ctx.in;

	this->_target = ctx.obj();
	this->_owner = ctx.player();
	this->_ownerIndex = in.u32();
	this->_position = in.vec2<float>();
	this->_startPos = in.vec2<float>();
	this->_targetPos = in.vec2<float>();
	this->_trailInterval = in.u32();
	this->_trailTimer = in.u32();
	this->_damageRamp = in.u32();
	this->_rampDelay = in.u32();
	this->_rampTimer = in.u32();
	this->_damage = in.u32();
	this->_range = in.u32();
	this->_bounce = in.u32();
	this->_velocity = in.f32();
	this->_gravity = in.f32();
	this->_height = in.f32();
	this->_speed = in.f32();
	this->_hitTravel = in.boolean();
	this->_homing = in.boolean();
	this->_arc = in.boolean();
	this->_shadow = in.boolean();
	this->_falling = in.boolean();
	this->_blockedByWall = in.boolean();
	this->_disposable = in.boolean();

	size_t anims = in.size();

	assert_exp(anims == this->_anims.size());
	for (ConditionalAnim &anim : this->_anims)
		anim.loadState(in);
}

void Projectile::_hit(bool hitMe)
{
	this->manager->hitSource = this;
	this->manager->weaponUsedAt(this->_damage, this->_weapon, this->_position, this->_ownerIndex, hitMe ? nullptr : this->_parent);
	this->manager->hitSource = nullptr;
}

void Projectile::update()
{
#ifdef _DEBUG
	if (this->manager && this->manager->debugOptions.projectiles) {
		this->_history.push_back({this->_position, this->_height || !this->_arc ? this->_height : this->getArcHeight(this->_position)});
		if (this->_history.size() > DEBUG_PROJECTILE_TRAIL)
			this->_history.pop_front();
	}
#endif
	this->_trailTimer++;
	if (this->_trail && this->_trailTimer > this->_trailInterval) {
		this->_trailTimer = 0;
		this->manager->spawnEffect(*this->_trail, {this->_position.x, this->_position.y - this->_height}, this->_owner);
	}
	if (this->_homing && this->_target)
		this->_targetPos = this->_target->getPosition() + this->_target->getSize() / 2;
	if (this->_rampDelay <= this->_rampTimer) {
		this->_damage += this->_damageRamp;
		this->_rampTimer = 0;
	} else
		this->_rampTimer++;

	auto diff = this->_targetPos - this->_position;

	diff.normalize();
	diff *= this->_speed;
	this->_position += diff;

	auto diff2 = this->_targetPos - this->_position;

	if (this->_falling) {
		this->_height += this->_velocity;
		this->_velocity -= this->_gravity;
		if (this->_height <= 0) {
			if (this->_bounce == 0) {
				const Effect *hitEffect = this->_weapon->getHitEffect();

				this->_disposable = false;
				if (hitEffect)
					this->manager->spawnEffect(*hitEffect, this->_position, this->_owner);
				this->_hit(true);
				this->_disposable = true;
			} else {
				this->_velocity *= -0.5;
				this->_height = 0;
				this->_bounce--;
			}
		}
	} else if (
		this->_position == this->_targetPos ||
		(diff.x > 0) != (diff2.x > 0) ||
		(diff.y > 0) != (diff2.y > 0) ||
		(this->_range && this->_position.distance(this->_startPos) >= this->_range) ||
		(this->_blockedByWall && this->manager->getObjectInArea(this->_position, {1, 1}, true, [](const GameObject *o){
			return o->isWall();
		}))
	) {
		const Effect *hitEffect = this->_weapon->getHitEffect();

		this->_disposable = false;
		if (hitEffect)
			this->manager->spawnEffect(*hitEffect, this->_position, this->_owner);
		this->_hit(true);
		this->_disposable = true;
		return;
	}
	if (this->_hitTravel)
		this->_hit(false);

	float angle = this->_position.angle(this->_targetPos);
	auto &anim = this->_anims[angleToDirection(angle, this->_anims.size())];

	if (anim())
		anim.update();
}

void Projectile::_displayAnim(sf::RenderTarget &canvas, Animation &anim, Vector2f offset) const
{
	auto [sprite, shader] = anim.getSprite(canvas, this->_position);
	float scale = 1.f;

	if (this->_parent)
		scale = this->_parent->getFaction().getObjectScale();
	Animation::scaleSprite(sprite, scale);

	auto pos = sprite.getPosition();
	sf::RenderStates states;

	states.shader = shader;
	if (this->_shadow || this->_height != 0) {
		sprite.setPosition({
			pos.x + this->_position.x + offset.x,
			pos.y + this->_position.y + offset.y
		});
		sprite.setColor(sf::Color{0, 0, 0, 0x80});
		canvas.draw(sprite);
	}
	sprite.setColor(sf::Color::White);
	if (this->_height != 0) {
		sprite.setPosition({
			pos.x + this->_position.x + offset.x,
			pos.y + this->_position.y + offset.y - this->_height
		});
	} else if (this->_arc) {
		float height = this->getArcHeight(this->_position);

		sprite.setPosition({
			pos.x + this->_position.x + offset.x,
			pos.y + this->_position.y + offset.y - height
		});
	} else
		sprite.setPosition({
			pos.x + this->_position.x + offset.x,
			pos.y + this->_position.y + offset.y
		});
	using Factor = sf::BlendMode::Factor;
	using Equation = sf::BlendMode::Equation;
	switch (anim.getBlending()) {
	case Animation::BLEND_ADD:
		states.blendMode = sf::BlendAdd;
		break;
	case Animation::BLEND_SUB:
		states.blendMode = sf::BlendMode{
			Factor::SrcAlpha, Factor::One, Equation::ReverseSubtract,
			Factor::One, Factor::One, Equation::ReverseSubtract
		};
		break;
	case Animation::BLEND_ALPHA:
		states.blendMode = sf::BlendAlpha;
		break;
	}
	canvas.draw(sprite, states);
}

void Projectile::render(sf::RenderTarget &canvas, int layer)
{
	float angle = this->_position.angle(this->_targetPos);
	auto &anim = this->_anims[angleToDirection(angle, this->_anims.size())];

	if (anim.getLayer() == layer && anim())
		this->_displayAnim(canvas, anim.getAnim());
}

void Projectile::clean()
{
	if (this->_parent && this->_parent->isDisposable())
		this->_parent = nullptr;
	if (this->_target && this->_target->isDisposable())
		this->_target = nullptr;
}

bool Projectile::isDisposable() const
{
	return this->_disposable;
}

const GameObject *Projectile::getParent() const
{
	return this->_parent;
}

const GameObject *Projectile::getTarget() const
{
	return this->_target;
}

const Weapon *Projectile::getWeapon() const
{
	return this->_weapon;
}

Vector2f Projectile::getPosition() const
{
	return this->_position;
}

Vector2f Projectile::getStartPosition() const
{
	return this->_startPos;
}

Vector2f Projectile::getTargetPosition() const
{
	return this->_targetPos;
}

float Projectile::getHeight() const
{
	return this->_height;
}

float Projectile::getSpeed() const
{
	return this->_speed;
}

unsigned Projectile::getDamage() const
{
	return this->_damage;
}

unsigned Projectile::getRange() const
{
	return this->_range;
}

bool Projectile::isHoming() const
{
	return this->_homing;
}

bool Projectile::isArc() const
{
	return this->_arc;
}

bool Projectile::isFalling() const
{
	return this->_falling;
}

bool Projectile::isHitTravel() const
{
	return this->_hitTravel;
}

const std::deque<Projectile::TrailPoint> &Projectile::getTrail() const
{
	return this->_history;
}

float Projectile::getArcHeight(Vector2f position) const
{
	const double a = 16;
	double b = this->_targetPos.distance(this->_startPos);

	if (b <= 0)
		return 0;

	double x = this->_targetPos.distance(position);
	double xmb2 = x - b / 2;

	return a - a * ((xmb2 * xmb2) / (b / 4) / b);
}

std::vector<Projectile::TrailPoint> Projectile::simulateFall() const
{
	std::vector<TrailPoint> result;
	Vector2f pos = this->_position;
	float height = this->_height;
	float velocity = this->_velocity;
	unsigned bounce = this->_bounce;

	for (unsigned i = 0; i < 1000; i++) {
		Vector2f diff = this->_targetPos - pos;

		if (diff.magnitude2() > 0) {
			diff.normalize();
			diff *= this->_speed;
			pos += diff;
		}
		height += velocity;
		velocity -= this->_gravity;
		result.push_back({pos, std::max(height, 0.f)});
		if (height <= 0) {
			if (bounce == 0)
				break;
			velocity *= -0.5;
			height = 0;
			bounce--;
		}
	}
	return result;
}

void Projectile::pushUserType(sol::state &state)
{
	sol::usertype<Projectile> type = state.new_usertype<Projectile>("Projectile");

	type["manager"] = &Projectile::manager;
	type["update"] = &Projectile::update;
	type["render"] = [](Projectile &projectile, int layer) { projectile.render(game->screen->getRenderTarget(), layer); };
	type["disposable"] = sol::property(&Projectile::isDisposable);
}
