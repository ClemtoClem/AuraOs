#pragma once

/**
 * @file boot_screen.hpp
 * @brief Ecran de demarrage, commun au noyau et au greeter du userland.
 *
 * Le noyau dessine cet ecran des que le framebuffer existe ; le service
 * d'affichage le reprend ensuite (`ui::Greeter`, mode Boot) pour les etapes du
 * userland. Les deux appellent la meme fonction, `RenderRow`, avec la meme
 * disposition : au passage de relais, aucun pixel ne change, seule la
 * progression continue. Il n'y a donc qu'un ecran de demarrage, du premier
 * pixel a la connexion.
 *
 * ## Rendu par lignes
 * `RenderRow` remplit une ligne logique complete (fond, logo, textes, barre,
 * liste des etapes). Le noyau ecrit chaque ligne d'un coup dans le
 * framebuffer : jamais de fond efface puis redessine, donc pas de
 * scintillement, et aucun tampon d'image complet avant que le tas n'existe.
 * Les formes sont lissees par 16 echantillons par pixel, en entiers.
 *
 * ## Espace logique
 * La disposition est exprimee dans l'espace logique du compositeur (plafonne
 * a 1920x1080, voir `gfx::LayoutFor` cote userland) ; `PlacementFor` reproduit
 * ce calcul pour le noyau, qui agrandit d'un facteur entier sur un ecran 4K.
 *
 * Tout est en en-tete : le noyau et le userland compilent le meme code.
 */

#include <cstddef>
#include <cstdint>

#include "gfx/font_cp437.hpp"
#include "kernel/version.hpp"

namespace aura::kernel::gfx::boot {

	// --- Couleurs (0xRRGGBB), celles du theme sombre -----------------------

	inline constexpr std::uint32_t BACKGROUND_TOP = 0x0E1424;
	inline constexpr std::uint32_t BACKGROUND_BOTTOM = 0x05070D;
	inline constexpr std::uint32_t TEXT = 0xE6EAF0;
	inline constexpr std::uint32_t TEXT_DIM = 0x9AA5B5;
	inline constexpr std::uint32_t ACCENT = 0x4C9AFF;
	inline constexpr std::uint32_t ACCENT_HOVER = 0x6AACFF;
	inline constexpr std::uint32_t ACCENT_ACTIVE = 0x3B82DB;
	inline constexpr std::uint32_t LOGO_CORE = 0x9CE7FF;
	inline constexpr std::uint32_t SUCCESS = 0x4CC38A;
	inline constexpr std::uint32_t TRACK = 0x232A36;
	inline constexpr std::uint32_t BORDER = 0x343E4D;

	inline constexpr const char* TITLE = AURA_OS_NAME;
	inline constexpr const char* VERSION_LINE = AURA_OS_VERSION " \"" AURA_OS_CODENAME "\"";

	// --- Etapes ----------------------------------------------------------------

	/// La premiere etape est celle du noyau ; les suivantes sont celles du
	/// service d'affichage (`BootStep` dans services.cpp), dans l'ordre.
	inline constexpr std::size_t STEP_COUNT = 7;
	inline constexpr std::size_t KERNEL_STEP = 0;
	inline constexpr std::size_t FIRST_USER_STEP = 1;
	inline constexpr const char* STEPS_FR[STEP_COUNT] = {
		"Noyau et pilotes",    "Écrans et résolution", "Paramètres système",
		"Stockage persistant", "Comptes utilisateurs", "Fond d'écran",
		"Services système"};
	inline constexpr const char* STEPS_EN[STEP_COUNT] = {
		"Kernel and drivers", "Displays and resolution", "System settings",
		"Persistent storage", "User accounts",           "Wallpaper",
		"System services"};

	// --- Progression (pour mille) ------------------------------------------

	/// Part de la barre parcourue par le noyau : il fait l'essentiel du temps
	/// d'amorcage (pilotes, autotests).
	inline constexpr std::int32_t KERNEL_SHARE = 500;

	/// Avancement du noyau (0..100 %) ramene sur la barre.
	[[nodiscard]] constexpr std::int32_t KernelProgress(std::uint32_t percent) {
		if (percent > 100) percent = 100;
		return static_cast<std::int32_t>(percent) * KERNEL_SHARE / 100;
	}

	/// Cible de la barre pendant l'etape `step` du userland : sa part est a
	/// moitie parcourue, la barre avance donc pendant le travail.
	[[nodiscard]] constexpr std::int32_t StepProgress(std::size_t step, std::size_t count) {
		if (count <= FIRST_USER_STEP || step < FIRST_USER_STEP) return KERNEL_SHARE;
		const std::size_t steps = count - FIRST_USER_STEP;
		std::size_t index = step - FIRST_USER_STEP;
		if (index >= steps) index = steps - 1;
		return KERNEL_SHARE +
			   static_cast<std::int32_t>((index * 2 + 1) * static_cast<std::size_t>(1000 - KERNEL_SHARE) /
										 (2 * steps));
	}

	// --- Disposition -----------------------------------------------------------

	inline constexpr std::int32_t LOGO_SIZE = 96;
	inline constexpr std::int32_t TITLE_SCALE = 3;
	inline constexpr std::int32_t GAP = 16;
	inline constexpr std::int32_t LINE_HEIGHT = 16;
	inline constexpr std::int32_t COLUMN_WIDTH = 360;
	inline constexpr std::int32_t BAR_HEIGHT = 8;
	inline constexpr std::int32_t ROW_HEIGHT = 22;
	/// Largeur logique maximale : taille du tampon de ligne d'un appelant.
	inline constexpr std::int32_t MAX_WIDTH = 1920;

	struct Box {
		std::int32_t x = 0;
		std::int32_t y = 0;
		std::int32_t width = 0;
		std::int32_t height = 0;
		[[nodiscard]] constexpr bool HasRow(std::int32_t row) const {
			return row >= y && row < y + height;
		}
		[[nodiscard]] constexpr std::int32_t Bottom() const { return y + height; }
	};

	struct Layout {
		std::int32_t width = 0;
		std::int32_t height = 0;
		Box logo{};
		Box title{};
		Box version{};
		Box bar{};
		Box step{};
		Box detail{};
		Box list{};
	};

	/// Colonne centree : logo, titre, version, barre, etape, detail, liste.
	[[nodiscard]] constexpr Layout Compute(std::int32_t width, std::int32_t height,
										   std::size_t step_count) {
		Layout layout{};
		layout.width = width;
		layout.height = height;
		const std::int32_t list_height = static_cast<std::int32_t>(step_count) * ROW_HEIGHT + 8;
		const std::int32_t total = LOGO_SIZE + LINE_HEIGHT * TITLE_SCALE + LINE_HEIGHT + BAR_HEIGHT +
								   LINE_HEIGHT + LINE_HEIGHT + list_height + 6 * GAP;
		const std::int32_t center = width / 2;
		const std::int32_t column = center - COLUMN_WIDTH / 2;
		std::int32_t y = height > total ? (height - total) / 2 : 0;
		layout.logo = Box{center - LOGO_SIZE / 2, y, LOGO_SIZE, LOGO_SIZE};
		y += LOGO_SIZE + GAP;
		layout.title = Box{column, y, COLUMN_WIDTH, LINE_HEIGHT * TITLE_SCALE};
		y += layout.title.height + GAP;
		layout.version = Box{column, y, COLUMN_WIDTH, LINE_HEIGHT};
		y += LINE_HEIGHT + GAP;
		layout.bar = Box{column, y, COLUMN_WIDTH, BAR_HEIGHT};
		y += BAR_HEIGHT + GAP;
		layout.step = Box{column, y, COLUMN_WIDTH, LINE_HEIGHT};
		y += LINE_HEIGHT + GAP;
		layout.detail = Box{column, y, COLUMN_WIDTH, LINE_HEIGHT};
		y += LINE_HEIGHT + GAP;
		layout.list = Box{column, y, COLUMN_WIDTH, list_height};
		return layout;
	}

	/// Placement de l'espace logique sur l'ecran physique.
	struct Placement {
		std::int32_t width = 0;   ///< largeur logique
		std::int32_t height = 0;  ///< hauteur logique
		std::int32_t scale = 1;   ///< agrandissement entier
		std::int32_t x = 0;       ///< decalage physique de l'image logique
		std::int32_t y = 0;
	};

	/// Meme plafond que `gfx::LayoutFor` (userland) : 1920x1080 au plus, rapport
	/// d'aspect conserve. Un test du userland verifie que les deux concordent.
	[[nodiscard]] constexpr Placement PlacementFor(std::uint32_t physical_width,
												   std::uint32_t physical_height) {
		Placement placement{};
		if (physical_width == 0 || physical_height == 0) {
			placement.width = 800;
			placement.height = 600;
			return placement;
		}
		auto width = static_cast<std::int32_t>(physical_width);
		auto height = static_cast<std::int32_t>(physical_height);
		if (width > 1920) {
			height = (height * 1920) / width;
			width = 1920;
		}
		if (height > 1080) {
			width = (width * 1080) / height;
			height = 1080;
		}
		if (width < 320) width = 320;
		if (height < 200) height = 200;
		placement.width = width;
		placement.height = height;
		const std::int32_t scale_x = static_cast<std::int32_t>(physical_width) / width;
		const std::int32_t scale_y = static_cast<std::int32_t>(physical_height) / height;
		placement.scale = scale_x < scale_y ? scale_x : scale_y;
		if (placement.scale < 1) placement.scale = 1;
		placement.x = (static_cast<std::int32_t>(physical_width) - width * placement.scale) / 2;
		placement.y = (static_cast<std::int32_t>(physical_height) - height * placement.scale) / 2;
		if (placement.x < 0) placement.x = 0;
		if (placement.y < 0) placement.y = 0;
		return placement;
	}

	// --- Etat affiche ----------------------------------------------------------

	struct State {
		const char* const* steps = STEPS_FR;
		std::size_t step_count = STEP_COUNT;
		std::size_t current = KERNEL_STEP;  ///< etape en cours (anneau)
		bool finished = false;              ///< toutes les etapes sont faites
		std::int32_t progress = 0;          ///< barre, pour mille
		const char* detail = "";            ///< sous-etape, sous le nom de l'etape
	};

	// --- Rendu -------------------------------------------------------------------

	namespace detail {

		/// Melange `b` sur `a` ; `weight` de 0 (a) a 256 (b).
		[[nodiscard]] constexpr std::uint32_t Mix(std::uint32_t a, std::uint32_t b,
												  std::uint32_t weight) {
			const auto channel = [a, b, weight](std::uint32_t shift) {
				const std::uint32_t ca = (a >> shift) & 0xFFu;
				const std::uint32_t cb = (b >> shift) & 0xFFu;
				return ((ca * (256u - weight) + cb * weight) >> 8) << shift;
			};
			return channel(16) | channel(8) | channel(0);
		}

		/// Recouvrement (0..16 echantillons) d'une couleur d'opacite `alpha`.
		[[nodiscard]] constexpr std::uint32_t Over(std::uint32_t base, std::uint32_t colour,
												   std::int32_t coverage, std::uint32_t alpha = 255) {
			if (coverage <= 0) return base;
			return Mix(base, colour, static_cast<std::uint32_t>(coverage) * alpha * 16u / 255u);
		}

		// Les formes sont evaluees en huitiemes de pixel : les 16 echantillons
		// d'un pixel tombent sur 1/8, 3/8, 5/8 et 7/8 de chaque axe.

		/// Echantillons du pixel (x, y) dans le disque de centre (cx8, cy8).
		[[nodiscard]] constexpr std::int32_t Disc(std::int32_t x, std::int32_t y, std::int32_t cx8,
												  std::int32_t cy8, std::int32_t r8) {
			std::int32_t count = 0;
			for (std::int32_t i = 0; i < 4; ++i) {
				const std::int32_t dy = y * 8 + 1 + 2 * i - cy8;
				for (std::int32_t j = 0; j < 4; ++j) {
					const std::int32_t dx = x * 8 + 1 + 2 * j - cx8;
					if (dx * dx + dy * dy <= r8 * r8) ++count;
				}
			}
			return count;
		}

		/// Echantillons dans la gelule horizontale [left8, right8] x [cy8 +- r8].
		[[nodiscard]] constexpr std::int32_t Capsule(std::int32_t x, std::int32_t y, std::int32_t left8,
													 std::int32_t right8, std::int32_t cy8,
													 std::int32_t r8) {
			if (right8 - left8 < 2 * r8) r8 = (right8 - left8) / 2;
			if (r8 <= 0) return 0;
			const std::int32_t a = left8 + r8;
			const std::int32_t b = right8 - r8;
			std::int32_t count = 0;
			for (std::int32_t i = 0; i < 4; ++i) {
				const std::int32_t dy = y * 8 + 1 + 2 * i - cy8;
				for (std::int32_t j = 0; j < 4; ++j) {
					const std::int32_t sx = x * 8 + 1 + 2 * j;
					const std::int32_t nearest = sx < a ? a : (sx > b ? b : sx);
					const std::int32_t dx = sx - nearest;
					if (dx * dx + dy * dy <= r8 * r8) ++count;
				}
			}
			return count;
		}

		/// Le point (px, py) est-il a moins de r8 du segment [a, b] ?
		[[nodiscard]] constexpr bool NearSegment(std::int32_t px, std::int32_t py, std::int32_t ax,
												 std::int32_t ay, std::int32_t bx, std::int32_t by,
												 std::int32_t r8) {
			const std::int64_t vx = bx - ax;
			const std::int64_t vy = by - ay;
			const std::int64_t wx = px - ax;
			const std::int64_t wy = py - ay;
			const std::int64_t dot = wx * vx + wy * vy;
			const std::int64_t length2 = vx * vx + vy * vy;
			const std::int64_t r2 = static_cast<std::int64_t>(r8) * r8;
			if (dot <= 0) return wx * wx + wy * wy <= r2;
			if (dot >= length2) {
				const std::int64_t ex = px - bx;
				const std::int64_t ey = py - by;
				return ex * ex + ey * ey <= r2;
			}
			const std::int64_t cross = wx * vy - wy * vx;
			return cross * cross <= r2 * length2;
		}

		/// Coche dans une boite de 16 px dont le coin est (bx, by).
		[[nodiscard]] constexpr std::int32_t Check(std::int32_t x, std::int32_t y, std::int32_t bx,
												   std::int32_t by) {
			const std::int32_t ax = (bx + 4) * 8, ay = (by + 8) * 8;
			const std::int32_t mx = (bx + 7) * 8, my = (by + 11) * 8;
			const std::int32_t ex = (bx + 12) * 8, ey = (by + 5) * 8;
			std::int32_t count = 0;
			for (std::int32_t i = 0; i < 4; ++i) {
				const std::int32_t sy = y * 8 + 1 + 2 * i;
				for (std::int32_t j = 0; j < 4; ++j) {
					const std::int32_t sx = x * 8 + 1 + 2 * j;
					if (NearSegment(sx, sy, ax, ay, mx, my, 8) || NearSegment(sx, sy, mx, my, ex, ey, 8)) {
						++count;
					}
				}
			}
			return count;
		}

		/// Glyphe suivant d'un texte UTF-8, dans la table Unicode de la police.
		[[nodiscard]] inline std::uint16_t NextGlyph(const char*& text) {
			return GlyphIndex(DecodeUtf8(text));
		}

		[[nodiscard]] inline std::int32_t GlyphCount(const char* text) {
			std::int32_t count = 0;
			while (text != nullptr && *text != '\0') {
				(void)NextGlyph(text);
				++count;
			}
			return count;
		}

		/// Ligne `y` d'un texte dont le coin haut-gauche est (x, top).
		inline void TextRow(std::uint32_t* row, std::int32_t width, std::int32_t y, const char* text,
							std::int32_t x, std::int32_t top, std::int32_t scale,
							std::uint32_t colour) {
			const std::int32_t height = static_cast<std::int32_t>(FONT_HEIGHT) * scale;
			if (text == nullptr || y < top || y >= top + height) return;
			const std::int32_t line = (y - top) / scale;
			std::int32_t cursor = x;
			while (*text != '\0' && cursor < width) {
				const std::uint8_t bits = FONT_DATA[NextGlyph(text)][line];
				for (std::int32_t column = 0; column < static_cast<std::int32_t>(FONT_WIDTH); ++column) {
					if ((bits & (0x80u >> column)) == 0) continue;
					for (std::int32_t repeat = 0; repeat < scale; ++repeat) {
						const std::int32_t px = cursor + column * scale + repeat;
						if (px >= 0 && px < width) row[px] = colour;
					}
				}
				cursor += static_cast<std::int32_t>(FONT_WIDTH) * scale;
			}
		}

		inline void CenteredRow(std::uint32_t* row, std::int32_t width, std::int32_t y,
								const char* text, const Box& box, std::int32_t scale,
								std::uint32_t colour) {
			if (!box.HasRow(y)) return;
			const std::int32_t text_width =
				GlyphCount(text) * static_cast<std::int32_t>(FONT_WIDTH) * scale;
			TextRow(row, width, y, text, box.x + (box.width - text_width) / 2, box.y, scale, colour);
		}

		/// Logo : halo, anneau et noyau en degrade (comme `icons::DrawLogo`).
		inline void LogoRow(std::uint32_t* row, std::int32_t width, std::int32_t y, const Box& logo) {
			if (!logo.HasRow(y)) return;
			const std::int32_t cx8 = (logo.x * 2 + logo.width) * 4;
			const std::int32_t cy8 = (logo.y * 2 + logo.height) * 4;
			const std::int32_t radius8 = logo.width * 4;
			const std::int32_t core8 = logo.width * 2;
			// Degrade vertical du noyau, du cyan clair vers l'accent.
			std::int32_t into_core = y - (logo.y + logo.height / 4);
			if (into_core < 0) into_core = 0;
			std::uint32_t weight = static_cast<std::uint32_t>(into_core * 256 / (logo.height / 2));
			if (weight > 256u) weight = 256u;
			const std::uint32_t core_colour = Mix(LOGO_CORE, ACCENT_ACTIVE, weight);
			for (std::int32_t x = logo.x; x < logo.x + logo.width && x < width; ++x) {
				if (x < 0) continue;
				std::uint32_t pixel = row[x];
				pixel = Over(pixel, ACCENT_HOVER, Disc(x, y, cx8, cy8, radius8), 60);
				pixel = Over(pixel, ACCENT_HOVER,
							 Disc(x, y, cx8, cy8, radius8 - 4) - Disc(x, y, cx8, cy8, radius8 - 20));
				pixel = Over(pixel, core_colour, Disc(x, y, cx8, cy8, core8));
				row[x] = pixel;
			}
		}

		inline void BarRow(std::uint32_t* row, std::int32_t width, std::int32_t y, const Box& bar,
						   std::int32_t progress) {
			if (!bar.HasRow(y)) return;
			const std::int32_t left8 = bar.x * 8;
			const std::int32_t right8 = (bar.x + bar.width) * 8;
			const std::int32_t cy8 = (bar.y * 2 + bar.height) * 4;
			const std::int32_t r8 = bar.height * 4;
			if (progress < 0) progress = 0;
			if (progress > 1000) progress = 1000;
			const std::int32_t filled8 = left8 + (right8 - left8) * progress / 1000;
			for (std::int32_t x = bar.x; x < bar.x + bar.width && x < width; ++x) {
				if (x < 0) continue;
				std::uint32_t pixel = row[x];
				pixel = Over(pixel, BORDER, Capsule(x, y, left8, right8, cy8, r8));
				pixel = Over(pixel, TRACK, Capsule(x, y, left8 + 8, right8 - 8, cy8, r8 - 8));
				pixel = Over(pixel, ACCENT, Capsule(x, y, left8, filled8, cy8, r8));
				row[x] = pixel;
			}
		}

		inline void ListRow(std::uint32_t* row, std::int32_t width, std::int32_t y, const Box& list,
							const State& state) {
			if (!list.HasRow(y)) return;
			const std::int32_t index = (y - list.y - 4) / ROW_HEIGHT;
			if (y < list.y + 4 || index < 0 || static_cast<std::size_t>(index) >= state.step_count) {
				return;
			}
			const auto step = static_cast<std::size_t>(index);
			const std::int32_t top = list.y + 4 + index * ROW_HEIGHT;
			const bool done = state.finished || step < state.current;
			const bool current = !done && step == state.current;
			const std::int32_t bx = list.x + 4;
			if (y < top + 16) {
				const std::int32_t cx8 = (bx + 8) * 8;
				const std::int32_t cy8 = (top + 8) * 8;
				for (std::int32_t x = bx; x < bx + 16 && x < width; ++x) {
					if (x < 0) continue;
					std::uint32_t pixel = row[x];
					if (done) {
						pixel = Over(pixel, SUCCESS, Disc(x, y, cx8, cy8, 64), 60);
						pixel = Over(pixel, SUCCESS, Check(x, y, bx, top));
					} else if (current) {
						pixel = Over(pixel, ACCENT, Disc(x, y, cx8, cy8, 64) - Disc(x, y, cx8, cy8, 48));
						pixel = Over(pixel, ACCENT, Disc(x, y, cx8, cy8, 24));
					} else {
						pixel = Over(pixel, BORDER, Disc(x, y, cx8, cy8, 52) - Disc(x, y, cx8, cy8, 44));
					}
					row[x] = pixel;
				}
			}
			TextRow(row, width, y, state.steps[step], bx + 26, top, 1,
					done || current ? TEXT : TEXT_DIM);
		}

	} /* namespace detail */

	/// Couleur du fond (degrade vertical) sur la ligne `y`.
	[[nodiscard]] constexpr std::uint32_t BackgroundAt(std::int32_t y, std::int32_t height) {
		if (height <= 1 || y <= 0) return BACKGROUND_TOP;
		if (y >= height - 1) return BACKGROUND_BOTTOM;
		return detail::Mix(BACKGROUND_TOP, BACKGROUND_BOTTOM,
						   static_cast<std::uint32_t>(y) * 256u / static_cast<std::uint32_t>(height - 1));
	}

	/**
	 * @brief Remplit la ligne logique `y` de l'ecran de demarrage.
	 * @param row `layout.width` pixels XRGB8888.
	 */
	inline void RenderRow(std::uint32_t* row, const Layout& layout, const State& state, std::int32_t y) {
		const std::int32_t width = layout.width;
		const std::uint32_t background = BackgroundAt(y, layout.height);
		for (std::int32_t x = 0; x < width; ++x) row[x] = background;

		detail::LogoRow(row, width, y, layout.logo);
		detail::CenteredRow(row, width, y, TITLE, layout.title, TITLE_SCALE, TEXT);
		detail::CenteredRow(row, width, y, VERSION_LINE, layout.version, 1, TEXT_DIM);
		detail::BarRow(row, width, y, layout.bar, state.progress);
		const std::size_t current = state.current < state.step_count ? state.current
																	 : state.step_count - 1;
		if (state.step_count != 0) {
			detail::CenteredRow(row, width, y, state.steps[current], layout.step, 1, TEXT);
		}
		detail::CenteredRow(row, width, y, state.detail, layout.detail, 1, TEXT_DIM);
		detail::ListRow(row, width, y, layout.list, state);
	}

} /* namespace aura::kernel::gfx::boot */
