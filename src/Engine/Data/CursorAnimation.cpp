//
// Created by PinkySmile on 28/03/2026.
//

#include <vector>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <sol/sol.hpp>
#include "CursorAnimation.hpp"
#include "Utils.hpp"
#include "../Resources/Game.hpp"


CursorAnimation::CursorAnimation(const Mod &base, const nlohmann::json &json, const nlohmann::json &gen)
{
	for (auto jcursor : json)
		this->_frames.emplace_back(base, mergeObjects(jcursor, gen));
}

void CursorAnimation::update()
{
	this->_timer++;
	if (this->_timer >= this->_frames[this->_currentAnimation].getDuration()) {
		this->_currentAnimation++;
		this->_currentAnimation %= this->_frames.size();
		this->_timer = 0;
	}
}

void CursorAnimation::render() const
{
	sf::View old = game->screen->getView();
	sf::View v;

	if (game->game)
		v = game->game->makeScreenView();
	else
		v = sf::View{sf::FloatRect{
			{0, 0},
			{
				static_cast<float>(game->screen->getSize().x),
				static_cast<float>(game->screen->getSize().y)
			}
		}};

	auto pos = game->game ? game->game->getMousePosition() : game->screen->getMousePosition();
	auto frame = this->_frames[this->_currentAnimation];
	sf::Sprite cursor{frame.getTexture()};
	auto &offset = frame.getOffset();

	pos.x -= offset.x;
	pos.y -= offset.y;
	cursor.setPosition(sf::Vector2f(pos));

	game->screen->setView(v);
	game->screen->draw(cursor);
	game->screen->setView(old);
}

void CursorAnimation::pushUserType(sol::state &state)
{
	sol::usertype<CursorAnimation> type = state.new_usertype<CursorAnimation>("CursorAnimation");

	type["update"] = &CursorAnimation::update;
	type["render"] = &CursorAnimation::render;
}
