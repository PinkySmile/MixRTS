//
// Created by PinkySmile on 10/01/2026.
//

#ifndef MIXRTS_ANIMATION_HPP
#define MIXRTS_ANIMATION_HPP


#include <filesystem>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <sol/forward.hpp>
#include <SFML/Graphics/RenderTarget.hpp>
#include <SFML/Graphics/Shader.hpp>
#include "forward.hpp"
#include "Screen.hpp"
#include "Sprite.hpp"
#include "Vector.hpp"
#include "Utils.hpp"

//! Sprite prepared by Animation::getSprite(), plus the frame shader when one is loaded.
struct AnimationSprite {
	Sprite &sprite;
	sf::Shader *shader;
};

class MYDLL_API Animation {
public:
	enum Blending {
		BLEND_ALPHA,
		BLEND_ADD,
		BLEND_SUB
	};

	Animation(const Mod &base, const nlohmann::json &json);
	//! Prepares the sprite, applies shader uniforms, and returns the sprite with its shader (or nullptr).
	AnimationSprite getSprite(sf::RenderTarget &canvas, Vector2f position);
	void setColor(const HSLColor &color);
	HSLColor getColor() const;
	Blending getBlending() const;
	Vector2f getOffset() const;
	Vector2u getSize() const;
	[[nodiscard]] unsigned preload(HSLColor color) const;
	//! Scales a sprite prepared by getSprite(), including mirrored origins.
	static void scaleSprite(Sprite &sprite, float scale);

	static void pushUserType(sol::state &state);

private:
	enum Paletting {
		PAL_NONE,
		PAL_PALETTE,
		PAL_HUE,
		PAL_MASK
	};

	enum UniformSource {
		UNIFORM_SCREEN_TEXTURE,
		UNIFORM_SCREEN_SIZE,
		UNIFORM_THIS_POSITION,
		UNIFORM_THIS_OFFSET_POSITION,
		UNIFORM_NUMBER
	};

	struct ShaderUniform {
		std::string name;
		UniformSource source;
		float number = 0;
	};

	void _reloadPalette();
	void _loadShader(const Mod &base, const nlohmann::json &json);
	void _applyShaderUniforms(sf::RenderTarget &canvas, Vector2f position);
	static const sf::Texture &_canvasTexture(sf::RenderTarget &canvas);

	Sprite _sprite;
	Vector2f _offset = {0, 0};
	IntRect _bounds = {0, 0, 0, 0};
	Paletting _pal = PAL_NONE;
	Blending _blending = BLEND_ALPHA;
	HSLColor _color = {0, 0, 0};
	std::optional<std::filesystem::path> _file;
	std::vector<unsigned> _palIndices;
	std::string _palMask;
	bool _requiresPaletteReload = false;
	Vector2b _mirror = {false, false};
	std::shared_ptr<sf::Shader> _shader;
	std::vector<ShaderUniform> _uniforms;


	std::optional<std::array<Color, 256>> _cache;
};


#endif //MIXRTS_ANIMATION_HPP
