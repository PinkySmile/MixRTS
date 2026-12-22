//
// Created by PinkySmile on 09/11/2026.
//

#include "BaseUI.hpp"
#include "Debug/Profiler.hpp"


void MYDLL_API reloadViews(sf::RenderWindow &win, tgui::Gui &gui, Vector2u size, Vector2f offset, float uiScale, sf::FloatRect viewport)
{
	PROFILE_SCOPE("reload views");
	sf::View view{sf::FloatRect{
		offset,
		{
			static_cast<float>(size.x),
			static_cast<float>(size.y)
		}
	}};
	tgui::FloatRect viewGui{
		{0, 0},
		{
			size.x / uiScale,
			size.y / uiScale
		}
	};

	view.setViewport(viewport);
	win.setView(view);
	gui.setRelativeViewport({viewport.position.x, viewport.position.y, viewport.size.x, viewport.size.y});
	gui.setAbsoluteView(viewGui);
}

void MYDLL_API dispFPS(float frameTime)
{
	char details[96];
	auto old = game->screen->getView();
	auto stats = Profiler::get().getFrameStats(60);
	Vector2u size = game->screen->getSize();
	sf::View view{sf::FloatRect{
		{0, 0},
		size.to<float>()
	}};

	snprintf(details, sizeof(details), "%.2FFPS (l%.2fms a%.2fms w%.2fms)", std::round(1 / frameTime), stats.lastMs, stats.averageMs, stats.worstMs);
	game->screen->setView(view);
	game->screen->displayElement(sf::String(details), {0, size.y - 35.f}, size.x, Screen::ALIGN_RIGHT);
	game->screen->setView(old);
}