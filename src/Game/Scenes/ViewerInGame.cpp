//
// Created by PinkySmile on 24/12/2026.
//

#include "ViewerInGame.hpp"
#include "Resources/Game.hpp"
#include "Data/Player.hpp"

#define SET_LABEL_TEXT(label, txt) do { if (label) label->setText(txt); } while (0);

void ViewerInGame::_populateSubPanel(PlayerInfoPanel &panel)
{
	float apmF = panel.player->stats.actionTotal * 50.f * 60.f * this->_startParams.settings.speed / panel.player->stats.actions.size();
	char apmS[12];

	sprintf(apmS, "%.1f", apmF);
	SET_LABEL_TEXT(panel.playerName, panel.player->stats.name);
	SET_LABEL_TEXT(panel.kills, std::to_string(
		panel.player->stats.killsBU.first +
		panel.player->stats.killsBU.second +
		panel.player->stats.allyKillsBU.first +
		panel.player->stats.allyKillsBU.second
	));
	SET_LABEL_TEXT(panel.lost, std::to_string(
		panel.player->stats.lostBU.first +
		panel.player->stats.lostBU.second
	));
	SET_LABEL_TEXT(panel.apm, apmS);
	SET_LABEL_TEXT(panel.killsBU,
		std::to_string(panel.player->stats.killsBU.first) + "/" +
		std::to_string(panel.player->stats.killsBU.second)
	);
	SET_LABEL_TEXT(panel.lostBU,
		std::to_string(panel.player->stats.lostBU.first) + "/" +
		std::to_string(panel.player->stats.lostBU.second)
	);
	SET_LABEL_TEXT(panel.allyKillsBU,
		std::to_string(panel.player->stats.allyKillsBU.first) + "/" +
		std::to_string(panel.player->stats.allyKillsBU.second)
	);
	SET_LABEL_TEXT(panel.vision, std::to_string(static_cast<size_t>(panel.player->stats.vision * 100)) + "%");

	this->_displayResources(panel.player, panel.cash, panel.player->state.money, panel.player->state.systemMoney);
	this->_displayResources(panel.player, panel.assets, panel.player->stats.assets);
	this->_displayResources(panel.player, panel.spent, panel.player->stats.spent);
	this->_displayResources(panel.player, panel.killsValue, panel.player->stats.killsValue);
	this->_displayResources(panel.player, panel.lostValue, panel.player->stats.lostValue);
	this->_displayResources(panel.player, panel.allyKillsValue, panel.player->stats.allyKillsValue);
	this->_displayResources(panel.player, panel.earned, panel.player->stats.earned);
	this->_displayResources(panel.player, panel.wasted, panel.player->stats.wasted);
	// TODO: Add army value

	this->_displayPowerSupply(panel.player, panel.power);

	this->_displayObjects(panel.player, panel.objects);
	// TODO: Use a better check to know what is army or not
	this->_displayObjects(panel.player, panel.army,  [](const GameObject *obj) { return obj->canMove(); });
	this->_displayObjects(panel.player, panel.dumps, [](const GameObject *obj) { return !obj->getAcceptResources().empty(); });
	this->_displayObjects(panel.player, panel.activeIncome, [](const GameObject *obj) { return obj->getResourceStorage() != 0; });
	//this->_displayObjects(panel.player, panel.passiveIncome, [](const GameObject *obj) { return obj->hasPassiveIncome(); });
	this->_displayObjects(panel.player, panel.producers, [](const GameObject *obj) { return obj->getGivenQueue().has_value(); });

	this->_displayQueue(panel.player, panel.production);
}

ViewerInGame::PlayerInfoPanel ViewerInGame::_initSubPanel(const tgui::Panel::Ptr &panel, const Player &player)
{
	PlayerInfoPanel result;

	result.player = &player;
	result.playerName = panel->get<tgui::Label>("PlayerName");
	result.faction = panel->get<tgui::Picture>("Faction");
	result.army = panel->get<tgui::Panel>("Army");
	result.cash = panel->get<tgui::Panel>("Cash");
	result.assets = panel->get<tgui::Panel>("Assets");
	result.spent = panel->get<tgui::Panel>("Spent");
	result.power = panel->get<tgui::Panel>("Power");
	result.kills = panel->get<tgui::Label>("Kill");
	result.lost = panel->get<tgui::Label>("Lost");
	result.apm = panel->get<tgui::Label>("APM");
	result.killsBU = panel->get<tgui::Label>("BUKill");
	result.lostBU = panel->get<tgui::Label>("BULost");
	result.allyKillsBU = panel->get<tgui::Label>("AllyBUKill");
	result.killsValue = panel->get<tgui::Panel>("KillValue");
	result.lostValue = panel->get<tgui::Panel>("LostValue");
	result.allyKillsValue = panel->get<tgui::Panel>("AllyKillValue");
	result.vision = panel->get<tgui::Label>("Vision");
	result.earned = panel->get<tgui::Panel>("Earned");
	result.wasted = panel->get<tgui::Panel>("Wasted");
	result.dumps = panel->get<tgui::Panel>("Dumps");
	result.activeIncome = panel->get<tgui::Panel>("ActiveIncome");
	result.passiveIncome = panel->get<tgui::Panel>("PassiveIncome");
	result.production = panel->get<tgui::Panel>("Production");
	result.producers = panel->get<tgui::Panel>("Producers");
	result.objects = panel->get<tgui::Panel>("Objects");
	this->_populateSubPanel(result);
	return result;
}

void ViewerInGame::_initSubPanels(std::string name)
{
	auto tabs = this->_specPanel->get<tgui::ComboBox>("Tabs");
	auto panel = this->_specPanel->get<tgui::Panel>("InfoPanel");

	this->_playerPanels.clear();
	panel->removeAllWidgets();
	if (tabs->getSelectedItemIndex() == 0) {
		panel->setSize(0, 0);
		return;
	}

	auto &players = game->game->getPlayers();
	auto subPanel = tgui::Panel::create({700, 20});

	std::ranges::transform(name, name.begin(), [](char c) { return std::tolower(c); });
	name = "assets/gui/spectator/" + name;
	panel->setSize({700, players.size() * 20.f});
	subPanel->setPosition(0, 0);
	subPanel->loadWidgetsFromFile(name + "_title.gui");
	subPanel->getRenderer()->setBackgroundColor(tgui::Color{0, 0, 0, 0x40});
	panel->add(subPanel);
	for (size_t i = 0; i < players.size() - 1; i++) {
		subPanel = tgui::Panel::create({700, 20});
		subPanel->loadWidgetsFromFile(name + "_line.gui");
		subPanel->getRenderer()->setBackgroundColor(tgui::Color::Transparent);
		subPanel->setPosition(0, 20 * (i + 1));
		this->_playerPanels.push_back(this->_initSubPanel(subPanel, players[i]));
		panel->add(subPanel);
	}
}

void ViewerInGame::_init()
{
	this->_controlsUi = false;
	this->_specPanel = tgui::Panel::create();
	this->_specPanel->loadWidgetsFromFile("assets/gui/spectator/main.gui");
	this->_specPanel->getRenderer()->setBackgroundColor(tgui::Color::Transparent);

	auto tabs = this->_specPanel->get<tgui::ComboBox>("Tabs");
	auto pov = this->_specPanel->get<tgui::ComboBox>("PlayerPoV");
	auto button = this->_specPanel->get<tgui::Button>("Leave");
	auto panel = this->_specPanel->get<tgui::Panel>("InfoPanel");

	panel->setSize(0, 0);
	pov->addItem("None");
	for (auto &player : game->game->getPlayers())
		pov->addItem(player.stats.name);
	pov->setSelectedItemByIndex(0);
	tabs->setSelectedItemByIndex(0);

	tabs->onItemSelect([this](const tgui::String &name){
		this->_initSubPanels(name.toStdString());
	});
	pov->onItemSelect([this](unsigned) {
		this->_applyPov();
	});
	button->onClick([]{
		game->scene.switchScene("title_screen");
	});
	game->gui.add(this->_specPanel);
	this->_applyPov();
}

void ViewerInGame::_orderPanels(const std::vector<tgui::Panel::Ptr> &panels, const tgui::Panel::Ptr &parent)
{
	float total = 0;

	for (auto &pan : panels)
		total += pan->getSize().x;
	if (parent->getSize().x >= total) {
		float i = 0;

		for (auto &pan : panels | std::ranges::views::reverse) {
			pan->setPosition({ i, 0 });
			i += pan->getSize().x;
		}
	} else {
		size_t i = 0;
		float maxSize = 0;

		for (auto &pan : panels)
			maxSize = std::max(maxSize, pan->getSize().x);
		// TODO: Handle cameos with different sizes better
		total = parent->getSize().x - maxSize;
		for (auto &pan : panels | std::ranges::views::reverse) {
			pan->setPosition({ i++ * total / (panels.size() - 1) + maxSize - pan->getSize().x, 0 });
			pan->moveToBack();
		}
	}
}

void ViewerInGame::_displayPowerSupply(const Player *player, const tgui::Panel::Ptr &panel)
{
	if (!panel)
		return;

	float i = 0;
	float total = 0;
	std::unordered_map<std::string, std::pair<unsigned, unsigned>> map;
	std::vector<tgui::Widget::Ptr> widgets = panel->getWidgets();

	map["base:power"] = { player->state.consumedPower, player->state.producedPower };
	for (auto w : widgets) {
		std::string key = w->getWidgetName().toStdString();

		if (!map.contains(key) || map.at(key) == std::pair{0, 0})
			panel->remove(w);
	}
	for (auto &[key, value] : map) {
		if (value == std::pair{0, 0})
			continue;

		tgui::Panel::Ptr resPanel = panel->get<tgui::Panel>(key);
		tgui::Picture::Ptr resIcon;
		tgui::Label::Ptr resCount;

		if (resPanel) {
			resIcon = resPanel->get<tgui::Picture>("pic");
			resCount = resPanel->get<tgui::Label>("cnt");
		} else {
			tgui::Texture &texture = this->_getResourceTexture(player, key);
			tgui::Vector2u size = texture.getImageSize();

			resPanel = tgui::Panel::create();
			resIcon  = tgui::Picture::create();
			resCount = tgui::Label::create();
			resIcon->getRenderer()->setTexture(texture);
			resIcon->setSize({ size.x, size.y });
			resIcon->setPosition({0, "(20 - h) / 2"});
			resCount->setPosition({"pic.w", "(100% - h) / 2"});
			resCount->getRenderer()->setTextColor(tgui::Color::White);
			resCount->setAutoSize(true);
			resPanel->getRenderer()->setBackgroundColor(tgui::Color::Transparent);
			resPanel->add(resIcon, "pic");
			resPanel->add(resCount, "cnt");
			panel->add(resPanel, key);
		}
		resCount->setText(std::to_string(value.first) + "/" + std::to_string(value.second));
		resPanel->setSize({resCount->getSize().x + resCount->getPosition().x, 20});
		total += resCount->getSize().x + resCount->getPosition().x;
	}
	for (auto &[key, value] : map) {
		if (value == std::pair{0, 0})
			continue;

		tgui::Panel::Ptr resPanel = panel->get<tgui::Panel>(key);

		resPanel->setPosition({
			tgui::Layout{"(&.w - " + std::to_string(total) + ") / 2 + " + std::to_string(i)},
			0
		});
		i += resPanel->getSize().x;
	}
}

void ViewerInGame::_displayQueue(const Player *player, const tgui::Panel::Ptr &panel)
{
	if (!panel)
		return;

	std::vector<tgui::Widget::Ptr> widgets = panel->getWidgets();
	std::vector<std::tuple<std::string, std::string, float, float>> producing;
	std::vector<tgui::Panel::Ptr> elems;

	for (auto &[qkey, q] : player->state.queues) {
		std::string s = qkey + ":";

		if (q.params->behavior == FactionQueue::TYPE_STARPORT) {
			auto &e = q.entries.begin()->second;

			if (e.buildProgress == 0)
				continue;
			for (auto [ekey, num] : q.basket)
				while (num--)
					producing.emplace_back(s + ekey + std::to_string(num + 1), ekey, e.buildProgress, e.buildTime);
		} else for (auto &[ekey, e] : q.entries) {
			if (e.buildProgress != 0)
				producing.emplace_back(s + ekey, ekey, e.buildProgress, e.buildTime);
		}
	}
	for (auto w : widgets) {
		std::string key = w->getWidgetName().toStdString();
		auto it = std::ranges::find_if(producing, [key](const std::tuple<std::string, std::string, float, float> &t){
			return std::get<0>(t) == key;
		});

		if (it == producing.end())
			panel->remove(w);
	}
	for (auto &[key, build, value, max] : producing) {
		if (value == 0)
			continue;

		tgui::Panel::Ptr resPanel = panel->get<tgui::Panel>(key);
		tgui::Picture::Ptr resIcon;
		tgui::Label::Ptr resCount;
		tgui::ProgressBar::Ptr resProgress;

		if (resPanel) {
			resIcon = resPanel->get<tgui::Picture>("pic");
			resCount = resPanel->get<tgui::Label>("cnt");
			resProgress = resPanel->get<tgui::ProgressBar>("pro");
		} else {
			const tgui::Texture *texture = player->getCameoFor(build);
			assert_exp(texture);
			tgui::Vector2u size = texture->getImageSize();
			float width = size.x * panel->getSize().y / size.y;

			resPanel    = tgui::Panel::create();
			resIcon     = tgui::Picture::create();
			resCount    = tgui::Label::create();
			resProgress = tgui::ProgressBar::create();

			resIcon->getRenderer()->setTexture(*texture);
			resIcon->setSize({ "100%", "100%" });
			resIcon->setPosition({ 0, 0 });

			resProgress->setMinimum(0);
			resProgress->setPosition({ 0, "&.h - h" });
			resProgress->setFillDirection(tgui::ProgressBar::FillDirection::LeftToRight);
			resProgress->setSize({ "100%", 4 });
			resProgress->getRenderer()->setBorders({});
			resProgress->getRenderer()->setBackgroundColor(tgui::Color::Transparent);
			resProgress->getRenderer()->setFillColor(tgui::Color::Green);

			resCount->setPosition({ "pic.w - w", "&.h - h" });
			resCount->setTextSize(8);
			resCount->getRenderer()->setTextColor(tgui::Color::White);
			resCount->getRenderer()->setTextOutlineColor(tgui::Color::Black);
			resCount->getRenderer()->setTextOutlineThickness(1);
			resCount->setAutoSize(true);

			resPanel->getRenderer()->setBackgroundColor(tgui::Color::Transparent);
			resPanel->setSize({ width, "100%" });
			resPanel->add(resIcon, "pic");
			resPanel->add(resProgress, "pro");
			resPanel->add(resCount, "cnt");
			panel->add(resPanel, key);
		}
		resCount->setText(std::to_string(static_cast<unsigned>(value * 100 / max)) + "%");
		resProgress->setValue(value);
		resProgress->setMaximum(max);
		elems.push_back(resPanel);
	}
	this->_orderPanels(elems, panel);
}

void ViewerInGame::_displayObjects(const Player *player, const std::unordered_map<std::string, unsigned> &map, const tgui::Panel::Ptr &panel)
{
	if (!panel)
		return;

	std::vector<tgui::Widget::Ptr> widgets = panel->getWidgets();
	std::vector<tgui::Panel::Ptr> elems;

	for (auto w : widgets) {
		std::string key = w->getWidgetName().toStdString();

		if (!map.contains(key) || map.at(key) == 0)
			panel->remove(w);
	}
	for (auto &[key, value] : map) {
		if (value == 0)
			continue;

		tgui::Panel::Ptr resPanel = panel->get<tgui::Panel>(key);
		tgui::Picture::Ptr resIcon;
		tgui::Label::Ptr resCount;

		if (resPanel) {
			resIcon = resPanel->get<tgui::Picture>("pic");
			resCount = resPanel->get<tgui::Label>("cnt");
		} else {
			const tgui::Texture *texture = player->getCameoFor(key);
			if (!texture) texture = &this->_defaultCameo;
			tgui::Vector2u size = texture->getImageSize();
			float width = size.x * panel->getSize().y / size.y;

			resPanel = tgui::Panel::create();
			resIcon  = tgui::Picture::create();
			resCount = tgui::Label::create();
			resIcon->getRenderer()->setTexture(*texture);
			resIcon->setSize({ "100%", "100%" });
			resIcon->setPosition({ 0, 0 });
			resCount->setPosition({"pic.w - w", "&.h - h"});
			resCount->setTextSize(10);
			resCount->getRenderer()->setTextColor(tgui::Color::White);
			resCount->getRenderer()->setTextOutlineColor(tgui::Color::Black);
			resCount->getRenderer()->setTextOutlineThickness(1);
			resCount->setAutoSize(true);
			resPanel->getRenderer()->setBackgroundColor(tgui::Color::Transparent);
			resPanel->setSize({ width, "100%" });
			resPanel->add(resIcon, "pic");
			resPanel->add(resCount, "cnt");
			panel->add(resPanel, key);
		}
		resCount->setText(std::to_string(value));
		elems.push_back(resPanel);
	}
	this->_orderPanels(elems, panel);
}

void ViewerInGame::_displayObjects(const Player *player, const tgui::Panel::Ptr &panel)
{
	if (!panel)
		return;

	std::unordered_map<std::string, unsigned> count;

	for (const GameObject *obj : player->state.myObjects)
		count[obj->getId()]++;
	this->_displayObjects(player, count, panel);
}

void ViewerInGame::_displayObjects(const Player *player, const tgui::Panel::Ptr &panel, const std::function<bool (const GameObject *)> &cb)
{
	if (!panel)
		return;

	std::unordered_map<std::string, unsigned> count;

	for (const GameObject *obj : player->state.myObjects)
		if (cb(obj))
			count[obj->getId()]++;
	this->_displayObjects(player, count, panel);
}

void ViewerInGame::_displayResources(const Player *player, const tgui::Panel::Ptr &panel, const std::map<std::string, unsigned> &map)
{
	if (!panel)
		return;

	float i = 0;
	float total = 0;
	std::vector<tgui::Widget::Ptr> widgets = panel->getWidgets();

	for (auto w : widgets) {
		std::string key = w->getWidgetName().toStdString();

		if (!map.contains(key) || map.at(key) == 0)
			panel->remove(w);
	}
	for (auto &[key, value] : map) {
		if (value == 0)
			continue;

		tgui::Panel::Ptr resPanel = panel->get<tgui::Panel>(key);
		tgui::Picture::Ptr resIcon;
		tgui::Label::Ptr resCount;

		if (resPanel) {
			resIcon = resPanel->get<tgui::Picture>("pic");
			resCount = resPanel->get<tgui::Label>("cnt");
		} else {
			tgui::Texture &texture = this->_getResourceTexture(player, key);
			tgui::Vector2u size = texture.getImageSize();

			resPanel = tgui::Panel::create();
			resIcon  = tgui::Picture::create();
			resCount = tgui::Label::create();
			resIcon->getRenderer()->setTexture(texture);
			resIcon->setSize({ size.x, size.y });
			resIcon->setPosition({0, "(20 - h) / 2"});
			resCount->setPosition({"pic.w", "(100% - h) / 2"});
			resCount->getRenderer()->setTextColor(tgui::Color::White);
			resCount->setAutoSize(true);
			resPanel->getRenderer()->setBackgroundColor(tgui::Color::Transparent);
			resPanel->add(resIcon, "pic");
			resPanel->add(resCount, "cnt");
			panel->add(resPanel, key);
		}
		resCount->setText(std::to_string(value));
		resPanel->setSize({resCount->getSize().x + resCount->getPosition().x, 20});
		total += resCount->getSize().x + resCount->getPosition().x;
	}
	for (auto &[key, value] : map) {
		if (value == 0)
			continue;

		tgui::Panel::Ptr resPanel = panel->get<tgui::Panel>(key);

		resPanel->setPosition({
			tgui::Layout{"(&.w - " + std::to_string(total) + ") / 2 + " + std::to_string(i)},
			0
		});
		i += resPanel->getSize().x;
	}
}

void ViewerInGame::_displayResources(const Player *player, const tgui::Panel::Ptr &panel, std::map<std::string, unsigned> map1, const std::map<std::string, unsigned> &map2)
{
	for (auto &[key, value] : map2)
		map1[key] += value;
	this->_displayResources(player, panel, map1);
}

tgui::Texture &ViewerInGame::_getResourceTexture(const Player *player, const std::string &name)
{
	auto pair = player->getResourceTexture(name);
	std::pair key = { pair.first ? pair.first->getName() : "", name };
	auto it = this->_cachedTextures.find(key);

	if (it != this->_cachedTextures.end())
		return it->second;

	tgui::Texture &result = this->_cachedTextures[key];

	result.load(pair.second.native());
	return result;
}

void ViewerInGame::_refreshStats()
{
	for (auto &panel : this->_playerPanels)
		this->_populateSubPanel(panel);
}

void ViewerInGame::_applyPov()
{
	auto pov = this->_specPanel->get<tgui::ComboBox>("PlayerPoV");
	int index = pov->getSelectedItemIndex();

	if (index <= 0)
		game->game->setControlledPlayer(UINT32_MAX);
	else
		game->game->setControlledPlayer(static_cast<size_t>(index - 1));
}

ViewerInGame::ViewerInGame(
	GameStartParams params,
	std::function<void(const std::string &)> &cb,
	const GameManager::UIFactory &factory,
	bool saveReplays,
	bool spawnStartingObjects
) :
	InGame(std::move(params), cb, factory, saveReplays, spawnStartingObjects)
{
	this->_init();
}

ViewerInGame::ViewerInGame(
	GameStartParams params,
	std::shared_ptr<const SaveStateFile> state,
	std::function<void(const std::string &)> &cb
) :
	InGame(std::move(params), std::move(state), cb)
{
	this->_init();
}

ViewerInGame::ViewerInGame(GameStartParams &params, std::function<void(const std::string &)> &cb) :
	InGame(params, cb)
{
	this->_init();
}

ViewerInGame::~ViewerInGame()
{
	if (this->_specPanel)
		game->gui.remove(this->_specPanel);
}

void ViewerInGame::update()
{
	auto tick = game->game->getTick();

	InGame::update();
	if (tick != game->game->getTick())
		this->_refreshStats();
}

void ViewerInGame::renderAbove() const
{
	InGame::renderAbove();
	game->cursorHidden = false;
}

void ViewerInGame::consumeEvent(const sf::Event &event)
{
	if (event.is<sf::Event::FocusLost>())
		return;
	InGame::consumeEvent(event);
}

