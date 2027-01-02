//
// Created by PinkySmile on 12/11/2026.
//

#include "CombinedUI.hpp"
#include "Data/Player.hpp"
#include "Data/GameManager.hpp"
#include "Resources/Assert.hpp"
#include "Resources/Game.hpp"

CombinedUI::CombinedUI(
	const std::vector<Faction> &factions,
	UIState *uiState,
	GameManager *manager,
	Player *owner,
	std::vector<MapState> &mapStates,
	size_t
) :
	_manager(manager),
	_owner(owner),
	_currentUi(owner->state.factionIndex)
{
	assert_exp(this->_currentUi < factions.size());
	for (size_t i = 0; i < factions.size(); i++)
		this->_uis.emplace_back(factions[i].createUI(uiState, manager, owner, &mapStates[i]));
}

CombinedUI::~CombinedUI()
{
	for (auto &ui : this->_uis)
		if (ui)
			game->gui.remove(ui->getPanel());
}

void CombinedUI::_updateUis()
{
	for (auto &ui : this->_uis)
		if (ui)
			ui->update();
}

void CombinedUI::_applyUi(size_t index)
{
	this->_currentUi = index;
	for (size_t i = 0; i < this->_uis.size(); i++)
		if (this->_uis[i])
			this->_uis[i]->setEnabled(i == this->_currentUi && this->_enabled);
}

void CombinedUI::_record(const ReplayAction &action)
{
	auto frame = static_cast<uint32_t>(this->_manager->getTick());

	// Tick 0 is before the first simulation step. File frame 0 is tick 1, so keep the tag in range.
	if (frame == 0)
		frame = 1;

	RecordedAction recorded{frame, action};

	this->_recorded.push_back(recorded);

	std::vector<uint8_t> bytes;
	ReplayData::encodeAction(bytes, recorded);
	this->_journal.append(bytes.data(), bytes.size());
}

void CombinedUI::_record(const UI::Event &event)
{
	this->_record(std::visit([](auto &&arg) -> ReplayAction {
		return arg;
	}, event));
}

std::vector<ReplayAction> CombinedUI::takeEnvironmentChanges()
{
	std::vector<ReplayAction> changes;
	auto size = game->screen->getSize();
	Vector2u current{size.x, size.y};

	if (!this->_haveEnvironment) {
		this->_screenSize = current;
		this->_uiScale = guiScale;
		this->_haveEnvironment = true;
		changes.push_back(ScreenSizeChanged{current});
		changes.push_back(SettingsChanged{guiScale});
		return changes;
	}
	if (current != this->_screenSize) {
		this->_screenSize = current;
		changes.push_back(ScreenSizeChanged{current});
	}
	if (guiScale != this->_uiScale) {
		this->_uiScale = guiScale;
		changes.push_back(SettingsChanged{guiScale});
	}
	return changes;
}

void CombinedUI::_captureInput()
{
	auto tick = static_cast<uint32_t>(this->_manager->getTick());

	// A shake freeze advances the tick without updating players. Repeat the last sample.
	while (this->_inputs.size() + 1 < tick)
		this->_inputs.push_back(this->_lastInput);

	if (this->_owner->isEnabled()) {
		size_t room = 255;

		// Leave room for the actions already recorded on this tick.
		for (const RecordedAction &recorded : this->_recorded)
			if (recorded.frame == tick && room > 0)
				room--;

		TickInput sample = this->_manager->sampleInput(room);

		this->_lastInput = sample.input;
		this->_haveInput = true;
		for (const ReplayAction &action : sample.actions)
			this->_record(action);
	} else if (this->_haveInput) {
		// The debug menu is looking at someone else. Keep the last mouse and camera, and drop the keys.
		this->_lastInput.keys.reset();
	}
	this->_inputs.push_back(this->_lastInput);
}

void CombinedUI::update()
{
	this->_updateUis();
	for (const ReplayAction &action : this->takeEnvironmentChanges())
		this->_record(action);
	this->_captureInput();
}

void CombinedUI::updateRender()
{
	for (auto &ui : this->_uis)
		if (ui)
			ui->updateRender();
}

void CombinedUI::render(sf::RenderTarget &canvas)
{
	if (this->_uis[this->_currentUi])
		this->_uis[this->_currentUi]->render(canvas);
}

void CombinedUI::renderUI(sf::RenderTarget &canvas)
{
	if (this->_uis[this->_currentUi])
		this->_uis[this->_currentUi]->renderUI(canvas);
}

void CombinedUI::renderCursor(sf::RenderTarget &canvas)
{
	if (this->_uis[this->_currentUi])
		this->_uis[this->_currentUi]->renderCursor(canvas);
	else
		game->cursorHidden = false;
}

void CombinedUI::setEnabled(bool enabled)
{
	this->_enabled = enabled;
	this->_applyUi(this->_currentUi);
}

void CombinedUI::setEnabled(size_t index)
{
	assert_msg(index < this->_uis.size(), std::to_string(index));
	this->_applyUi(index);
	this->_record(UIChanged{static_cast<uint32_t>(index)});
}

void CombinedUI::mouseMoved(Vector2i pos)
{
	if (this->_uis[this->_currentUi])
		this->_uis[this->_currentUi]->mouseMoved(pos);
}

void CombinedUI::tileClicked(Vector2i pos)
{
	if (this->_uis[this->_currentUi])
		this->_uis[this->_currentUi]->tileClicked(pos);
}

void CombinedUI::onCancel(Vector2i pos)
{
	if (this->_uis[this->_currentUi])
		this->_uis[this->_currentUi]->onCancel(pos);
}

void CombinedUI::mouseReleased(Vector2i pos)
{
	if (this->_uis[this->_currentUi])
		this->_uis[this->_currentUi]->mouseReleased(pos);
}

bool CombinedUI::isMouseOnUi() const
{
	if (this->_uis[this->_currentUi])
		return this->_uis[this->_currentUi]->isMouseOnUi();
	return false;
}

void CombinedUI::onKeyPressed(sf::Keyboard::Key key, bool ctrl, bool shift, bool alt, bool meta)
{
	if (this->_uis[this->_currentUi])
		this->_uis[this->_currentUi]->onKeyPressed(key, ctrl, shift, alt, meta);
}

void CombinedUI::playEVA(UI::EVASound sound, unsigned int expireIn, unsigned int priority, unsigned int cooldown, const std::string &args)
{
	if (this->_uis[this->_currentUi])
		this->_uis[this->_currentUi]->playEVA(sound, expireIn, priority, cooldown, args);
}

void CombinedUI::setResult(bool won, bool lost)
{
	for (auto &ui : this->_uis)
		if (ui) {
			ui->won = won;
			ui->lost = lost;
		}
}

void CombinedUI::onStateRestored()
{
	for (auto &ui : this->_uis)
		if (ui)
			ui->onStateRestored();
}

void CombinedUI::setForcedCursor(std::optional<UI::Cursor> cursor)
{
	for (auto &ui : this->_uis)
		if (ui)
			ui->forcedCursor = cursor;
}

std::vector<std::shared_ptr<UI>> &CombinedUI::getUIs()
{
	return this->_uis;
}

const tgui::Texture *CombinedUI::getCameoFor(const std::string &name) const
{
	const tgui::Texture *texture = this->_uis[this->_owner->state.factionIndex]->getCameoFor(name);

	if (texture)
		return texture;
	for (auto &ui : this->_uis) {
		if (ui)
			texture = ui->getCameoFor(name);
		if (texture)
			return texture;
	}
	return nullptr;
}

std::optional<UI::Event> CombinedUI::pollEvent()
{
	for (auto &ui : this->_uis) {
		if (!ui)
			continue;
		if (auto event = ui->pollEvent()) {
			this->_record(*event);
			return event;
		}
	}
	return std::nullopt;
}

const std::vector<RecordedAction> &CombinedUI::getRecordedActions() const
{
	return this->_recorded;
}

const std::vector<ReplayInput> &CombinedUI::getRecordedInputs() const
{
	return this->_inputs;
}

CrashJournal &CombinedUI::getCrashJournal()
{
	return this->_journal;
}
