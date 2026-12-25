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

	//this->_displayResources(panel.cash, panel.player->state.money, panel.player->state.systemMoney);
	//this->_displayResources(panel.assets, panel.player->stats.assets);
	//this->_displayResources(panel.spent, panel.player->stats.spent);
	//this->_displayResources(panel.killsValue, panel.player->stats.killsValue);
	//this->_displayResources(panel.lostValue, panel.player->stats.lostValue);
	//this->_displayResources(panel.allyKillsValue, panel.player->stats.allyKillsValue);
	//this->_displayResources(panel.earned, panel.player->stats.earned);
	//this->_displayResources(panel.wasted, panel.player->stats.wasted);

	//this->_displayPowerSupply(panel.power, panel.player->stats.power);

	//this->_displayObjects(panel.army);
	//this->_displayObjects(panel.dumps);
	//this->_displayObjects(panel.activeIncome);
	//this->_displayObjects(panel.passiveIncome);
	//this->_displayObjects(panel.production);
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
	for (size_t i = 0; i < players.size(); i++) {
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

