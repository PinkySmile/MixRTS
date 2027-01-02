//
// Created by PinkySmile on 12/11/2026.
//

#ifndef MIXRTS_COMBINEDUI_HPP
#define MIXRTS_COMBINEDUI_HPP


#include <memory>
#include <vector>
#include <SFML/Graphics/RenderTarget.hpp>
#include "Data/Replay.hpp"
#include "Data/Faction.hpp"
#include "Data/Map.hpp"

class Player;

class MYDLL_API CombinedUI {
public:
	CombinedUI(
		const std::vector<Faction> &factions,
		UIState *uiState,
		GameManager *manager,
		Player *owner,
		std::vector<MapState> &mapStates,
		size_t playerIndex
	);
	virtual ~CombinedUI();

	virtual void update();
	void updateRender();
	void render(sf::RenderTarget &canvas);
	void renderUI(sf::RenderTarget &canvas);
	void renderCursor(sf::RenderTarget &canvas);
	void setEnabled(bool enabled);
	//! Switches the displayed interface and records a UIChanged action.
	virtual void setEnabled(size_t index);
	void mouseMoved(Vector2i pos);
	void tileClicked(Vector2i pos);
	void onCancel(Vector2i pos);
	void mouseReleased(Vector2i pos);
	[[nodiscard]] bool isMouseOnUi() const;
	void onKeyPressed(sf::Keyboard::Key key, bool ctrl, bool shift, bool alt, bool meta);
	void playEVA(UI::EVASound sound, unsigned expireIn, unsigned priority, unsigned cooldown, const std::string &args = "");
	void setResult(bool won, bool lost);
	void onStateRestored();
	void setForcedCursor(std::optional<UI::Cursor> cursor);
	std::vector<std::shared_ptr<UI>> &getUIs();
	[[nodiscard]] const tgui::Texture *getCameoFor(const std::string &name) const;

	virtual std::optional<UI::Event> pollEvent();
	[[nodiscard]] const std::vector<RecordedAction> &getRecordedActions() const;
	[[nodiscard]] const std::vector<ReplayInput> &getRecordedInputs() const;
	[[nodiscard]] CrashJournal &getCrashJournal();
	//! Screen size and UI scale changes since the previous call. The first call always reports both.
	[[nodiscard]] std::vector<ReplayAction> takeEnvironmentChanges();

protected:
	void _updateUis();
	void _applyUi(size_t index);
	void _record(const ReplayAction &action);
	void _record(const UI::Event &event);
	//! Records this tick's mouse, keys and camera. Rollback and replay playback override this to do nothing.
	virtual void _captureInput();

	GameManager *_manager;
	Player *_owner;
	std::vector<std::shared_ptr<UI>> _uis;
	size_t _currentUi = 0;
	bool _enabled = false;
	std::vector<RecordedAction> _recorded;
	std::vector<ReplayInput> _inputs;
	ReplayInput _lastInput;
	bool _haveInput = false;
	CrashJournal _journal;

private:
	bool _haveEnvironment = false;
	Vector2u _screenSize;
	float _uiScale = 1;
};


#endif //MIXRTS_COMBINEDUI_HPP
