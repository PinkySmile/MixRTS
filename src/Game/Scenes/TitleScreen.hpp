//
// Created by PinkySmile on 09/11/2026.
//

#ifndef MIXRTS_TITLESCREEN_HPP
#define MIXRTS_TITLESCREEN_HPP


#include <functional>
#include <TGUI/Widgets/Panel.hpp>

#include "../UI/ColorPlaneWidget.hpp"
#include "../UI/ColorSliderWidget.hpp"
#include "Network/Lobby/ClientConnection.hpp"
#include "Resources/IScene.hpp"
#include "Resources/SceneArgument.hpp"

class TitleScreen : public IScene {
private:
	struct PlayerUI {
		tgui::Panel::Ptr panel;
		tgui::Button::Ptr color;
		tgui::Button::Ptr player;
		tgui::ComboBox::Ptr team;
		tgui::ComboBox::Ptr spawn;
		tgui::ComboBox::Ptr faction;
	};

	unsigned _anim = 0;
	unsigned _animTimer = 0;
	std::shared_ptr<Lobby::ClientConnection> _lobby;
	GameStartArgs _netArgs;
	std::vector<Lobby::LobbyPlayer> _netPlayers;
	bool _network = false;
	bool _refreshing = false;
	bool _leavePending = false;
	std::optional<std::string> _leaveMessage;
	std::optional<std::pair<Faction, tgui::Picture::Ptr>> _animShowing;
	MapInfo _map;
	tgui::Panel::Ptr _panel;
	tgui::Panel::Ptr _addButton;
	std::vector<PlayerUI> _playerPanels;
	tgui::Panel::Ptr _mapContainer;
	std::vector<tgui::Panel::Ptr> _mapPanels;
	ColorSliderWidget::Ptr _slider;
	ColorPlaneWidget::Ptr _plane;

	void _joinLobby(sf::IpAddress addr, unsigned short port);
	void _openPlayDialog();
	void _openHostDialog();
	void _openJoinDialog();
	void _hostLobby(unsigned short tcp, unsigned short udp);
	void _initConnecting(const std::string &text);
	void _bindLobby();
	void _unbindLobby();
	void _leaveNetLobby(std::optional<std::string> message = std::nullopt);
	void _showNetLobby();
	void _refreshNetLobby();
	void _syncNetPlayers();
	void _onNetSettings();
	void _applyNetControls();
	void _commitNet(size_t index, const std::function<void (PlayerArg &)> &edit);
	GameStartArgs &_lobbyArgs();
	void _initTitle();
	void _initLobby();
	void _initMapSelect();
	void _openReplayDialog(const std::string &scene);
	void _openColorWindow(size_t i);
	void _updateImage();
	void _loadReplay(const std::filesystem::path &path, const std::string &scene);
	void _openLoadDialog();
	void _loadState(const std::filesystem::path &path);
	void _updateMapLobby(
		tgui::Picture::Ptr map,
		tgui::Label::Ptr size,
		tgui::Label::Ptr name,
		tgui::Label::Ptr origin,
		tgui::Label::Ptr author,
		tgui::Label::Ptr objects,
		Vector2u maxSize
	);
	void _addPlayerPanels(tgui::Panel::Ptr players, tgui::Button::Ptr start);
	void _updatePlayerList(tgui::Button::Ptr start);
	void _placeMapsInPanel();
	void _updateSettings(tgui::Panel::Ptr panel);
	void _refreshNetSettings();

public:
	explicit TitleScreen(std::optional<std::string> message = {}, std::optional<std::pair<sf::IpAddress, unsigned short>> connect = {});
	~TitleScreen() override;
	void render() const override;
	void renderAbove() const override;
	void update() override;
	void consumeEvent(const sf::Event &event) override;
	[[nodiscard]] tgui::Panel::Ptr getPanel() const override;

	static TitleScreen *create(SceneArguments *);
};


#endif //MIXRTS_TITLESCREEN_HPP
