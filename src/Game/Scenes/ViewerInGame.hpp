//
// Created by PinkySmile on 24/12/2026.
//

#ifndef MIXRTS_VIEWERINGAME_HPP
#define MIXRTS_VIEWERINGAME_HPP


#include "InGame.hpp"

class ViewerInGame : public InGame {
protected:
	struct PlayerInfoPanel {
		const Player *player;
		tgui::Picture::Ptr faction;
		tgui::Label::Ptr playerName;
		tgui::Label::Ptr kills;
		tgui::Label::Ptr lost;
		tgui::Label::Ptr apm;
		tgui::Label::Ptr killsBU;
		tgui::Label::Ptr lostBU;
		tgui::Label::Ptr allyKillsBU;
		tgui::Label::Ptr vision;
		tgui::Panel::Ptr army;
		tgui::Panel::Ptr cash;
		tgui::Panel::Ptr assets;
		tgui::Panel::Ptr spent;
		tgui::Panel::Ptr power;
		tgui::Panel::Ptr killsValue;
		tgui::Panel::Ptr lostValue;
		tgui::Panel::Ptr allyKillsValue;
		tgui::Panel::Ptr earned;
		tgui::Panel::Ptr wasted;
		tgui::Panel::Ptr dumps;
		tgui::Panel::Ptr activeIncome;
		tgui::Panel::Ptr passiveIncome;
		tgui::Panel::Ptr producers;
		tgui::Panel::Ptr production;
		tgui::Panel::Ptr objects;
	};

	tgui::Panel::Ptr _specPanel;
	tgui::Texture _defaultCameo{"assets/gui/spectator/default_cameo.png"};
	std::vector<PlayerInfoPanel> _playerPanels;
	std::map<std::pair<std::string, std::string>, tgui::Texture> _cachedTextures;

	void _init();
	void _orderPanels(const std::vector<tgui::Panel::Ptr> &panels, const tgui::Panel::Ptr &parent);
	void _displayPowerSupply(const Player *player, const tgui::Panel::Ptr &panel);
	void _displayQueue(const Player *player, const tgui::Panel::Ptr &panel);
	void _displayObjects(const Player *player, const tgui::Panel::Ptr &panel);
	void _displayObjects(const Player *player, const tgui::Panel::Ptr &panel, const std::function<bool (const GameObject *)> &cb);
	void _displayObjects(const Player *player, const std::unordered_map<std::string, unsigned> &objs, const tgui::Panel::Ptr &panel);
	void _displayResources(const Player *player, const tgui::Panel::Ptr &panel, const std::map<std::string, unsigned> &map);
	void _displayResources(const Player *player, const tgui::Panel::Ptr &panel, std::map<std::string, unsigned> map1, const std::map<std::string, unsigned> &map2);
	tgui::Texture &_getResourceTexture(const Player *player, const std::string &name);
	void _populateSubPanel(PlayerInfoPanel &panel);
	PlayerInfoPanel _initSubPanel(const tgui::Panel::Ptr &panel, const Player &player);
	void _initSubPanels(std::string name);
	void _refreshStats();
	void _applyPov();

	ViewerInGame(GameStartParams params, std::function<void (const std::string &)> &cb, const GameManager::UIFactory &factory, bool saveReplays, bool spawnStartingObjects = true);
	ViewerInGame(GameStartParams params, std::shared_ptr<const SaveStateFile> state, std::function<void (const std::string &)> &cb);

public:
	ViewerInGame(GameStartParams &params, std::function<void (const std::string &)> &cb);
	~ViewerInGame() override;

	void update() override;
	void renderAbove() const override;
	void consumeEvent(const sf::Event &event) override;
};


#endif //MIXRTS_VIEWERINGAME_HPP