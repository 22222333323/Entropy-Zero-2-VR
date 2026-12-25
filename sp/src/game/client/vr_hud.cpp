#include "cbase.h"
#ifdef EZ2_VR
#include "vr_hud.h"
#include "vr_manager.h"
#include "vr_base_weapon.h"
#include "vr_magazine_profiles.h"
#include "vr_shared_bridge.h"
#include "vr_weapon_system.h"
#include "c_basehlplayer.h"
#include "hl2/basehlcombatweapon_shared.h"
#include "hud.h"
#include "usercmd.h"
#include "in_buttons.h"
#include "vgui/ILocalize.h"
#include "vgui/IScheme.h"
#include "vgui/ISurface.h"
#include "vgui_controls/Panel.h"
#include "VGuiMatSurface/IMatSystemSurface.h"
#include "dlight.h"
#include "iefx.h"
#include "filesystem.h"
#include "engine/ivmodelrender.h"
#include "ivrenderview.h"
#include "KeyValues.h"
#include "materialsystem/imaterial.h"
#include "materialsystem/imaterialvar.h"
#include "model_types.h"
#include "view_shared.h"
#include "tier2/renderutils.h"
#include "tier0/memdbgon.h"

#pragma comment( linker, "/EXPORT:EZ2VR_ReadPouchPosV1=_EZ2VR_ReadPouchPosV1" )

namespace
{
	ConVar ez2vr_spatial_hud( "ez2vr_spatial_hud", "1", FCVAR_ARCHIVE, "Show spatial wrist and weapon status panels in VR." );
	ConVar ez2vr_weapon_wheel( "ez2vr_weapon_wheel", "1", FCVAR_ARCHIVE, "Hold the existing next-weapon action to use a spatial weapon wheel." );
	ConVar ez2vr_squad_hold_time( "ez2vr_squad_hold_time", "0.22", FCVAR_ARCHIVE, "Seconds to hold Left X to activate VR Squad Command laser (short tap toggles NVG).", true, 0.10f, true, 0.80f );
	ConVar ez2vr_nvg_intensity( "ez2vr_nvg_intensity", "1.0", FCVAR_ARCHIVE, "Combine Red VR Night Vision optical visor intensity.", true, 0.2f, true, 1.5f );
	ConVar ez2vr_dicyanin_filter( "ez2vr_dicyanin_filter", "0", FCVAR_ARCHIVE, "Experimental 1911 coal-tar dye coating for Combine NVG lenses. Overwatch Medical confirms any distant figures are purely optical artifacts." );
	ConVar ez2vr_pouch_visible( "ez2vr_pouch_visible", "1", FCVAR_ARCHIVE, "Render a stationary 3D Combine tactical belt and labeled AMMO pouch on your waist in VR." );
	ConVar ez2vr_belt_forward( "ez2vr_belt_forward", "3.0", FCVAR_ARCHIVE, "Forward offset (inches) of the waist-belt ammo pouch from torso center.", true, -2.0f, true, 12.0f );
	ConVar ez2vr_belt_side( "ez2vr_belt_side", "9.5", FCVAR_ARCHIVE, "Off-hand hip lateral offset (inches) of the waist-belt ammo pouch.", true, 2.0f, true, 16.0f );
	ConVar ez2vr_belt_down( "ez2vr_belt_down", "25.0", FCVAR_ARCHIVE, "Vertical offset (inches) below eye height to place the ammo pouch on your waist belt.", true, 14.0f, true, 34.0f );

	// Panel pixel canvases & physical VR world widths (inches)
	constexpr int kWristWide = 240;
	constexpr int kWristTall = 184;
	constexpr float kWristWorldWidth = 4.6f;

	constexpr int kAmmoWide = 256;
	constexpr int kAmmoTall = 156;
	constexpr float kAmmoWorldWidth = 5.0f;

	constexpr int kWheelSize = 512;
	constexpr int kWheelCenterPixel = kWheelSize / 2;
	constexpr float kWheelWidth = 26.0f;
	constexpr float kHexRadius = 48.0f;
	constexpr float kHexSpacing = 1.13f;
	constexpr float kWheelCapture = 45.0f;
	constexpr float kWheelRetention = 51.0f;
	constexpr float kWheelCenterCapture = 42.0f;
	constexpr float kWheelCenterRetention = 48.0f;
	constexpr int kWheelEmptyHands = -2;
	constexpr float kSqrt3 = 1.7320508f;

	// Combine Tactical Red Hologram Palette
	const Color kRedPrimary( 255, 52, 46, 255 );
	const Color kRedBright( 255, 224, 214, 255 );
	const Color kRedSub( 255, 112, 98, 245 );
	const Color kRedGlow( 255, 34, 28, 145 );
	const Color kRedHalo( 255, 32, 26, 62 );
	const Color kRedDim( 120, 26, 24, 115 );
	const Color kSuitAccent( 255, 120, 82, 255 );
	const Color kSuitGlow( 255, 72, 36, 135 );
	const Color kWarnBright( 255, 152, 68, 255 );
	const Color kWarnGlow( 255, 86, 24, 165 );
	const Color kHexGlassIdle( 24, 6, 8, 206 );
	const Color kHexGlassHot( 88, 16, 18, 232 );
	const Color kHexGlassCenter( 18, 4, 6, 220 );

	struct HoloResources
	{
		bool initialized = false;
		int whiteTexId = -1;
		vgui::HFont fontHuge = vgui::INVALID_FONT;
		vgui::HFont fontHugeGlow = vgui::INVALID_FONT;
		vgui::HFont fontMed = vgui::INVALID_FONT;
		vgui::HFont fontMedGlow = vgui::INVALID_FONT;
		vgui::HFont fontSub = vgui::INVALID_FONT;
		vgui::HFont fontSubGlow = vgui::INVALID_FONT;
		vgui::HFont fontCue = vgui::INVALID_FONT;
		vgui::HFont fontCueGlow = vgui::INVALID_FONT;
		vgui::HFont fontSmall = vgui::INVALID_FONT;
		vgui::HFont fontSmallGlow = vgui::INVALID_FONT;

		static vgui::HFont MakeFont( vgui::ISurface *surface, int tall, int weight, int blur, int flags )
		{
			vgui::HFont f = surface->CreateFont();
			if ( f == vgui::INVALID_FONT )
				return vgui::INVALID_FONT;
			if ( surface->SetFontGlyphSet( f, "Bahnschrift", tall, weight, blur, 0, flags ) )
				return f;
			if ( surface->SetFontGlyphSet( f, "Arial", tall, weight, blur, 0, flags ) )
				return f;
			return vgui::INVALID_FONT;
		}

		void Ensure()
		{
			vgui::ISurface *surface = vgui::surface();
			if ( !surface )
				return;
			if ( whiteTexId < 0 || !surface->IsTextureIDValid( whiteTexId ) )
			{
				whiteTexId = surface->CreateNewTextureID( true );
				static const unsigned char kWhitePixel[4] = { 255, 255, 255, 255 };
				surface->DrawSetTextureRGBA( whiteTexId, kWhitePixel, 1, 1, 0, false );
			}
			if ( initialized )
				return;

			const int crispFlags = vgui::ISurface::FONTFLAG_ANTIALIAS | vgui::ISurface::FONTFLAG_CUSTOM;
			const int glowFlags = vgui::ISurface::FONTFLAG_ANTIALIAS | vgui::ISurface::FONTFLAG_GAUSSIANBLUR |
				vgui::ISurface::FONTFLAG_ADDITIVE | vgui::ISurface::FONTFLAG_CUSTOM;

			fontHuge = MakeFont( surface, 66, 800, 0, crispFlags );
			fontHugeGlow = MakeFont( surface, 66, 800, 4, glowFlags );
			fontMed = MakeFont( surface, 44, 800, 0, crispFlags );
			fontMedGlow = MakeFont( surface, 44, 800, 3, glowFlags );
			fontSub = MakeFont( surface, 30, 700, 0, crispFlags );
			fontSubGlow = MakeFont( surface, 30, 700, 3, glowFlags );
			fontCue = MakeFont( surface, 24, 800, 0, crispFlags );
			fontCueGlow = MakeFont( surface, 24, 800, 3, glowFlags );
			fontSmall = MakeFont( surface, 16, 700, 0, crispFlags );
			fontSmallGlow = MakeFont( surface, 16, 700, 2, glowFlags );
			initialized = true;
		}

		void Release()
		{
			if ( whiteTexId >= 0 && vgui::surface() && vgui::surface()->IsTextureIDValid( whiteTexId ) )
				vgui::surface()->DeleteTextureByID( whiteTexId );
			whiteTexId = -1;
		}
	};

	HoloResources s_holo;

	enum TextAlign_t { ALIGN_LEFT = 0, ALIGN_CENTER = 1, ALIGN_RIGHT = 2 };

	void DrawGlowText( vgui::ISurface *surface, vgui::HScheme scheme, int x, int y, const wchar_t *text,
		vgui::HFont coreFont, vgui::HFont glowFont, const Color &coreColor, const Color &glowColor,
		TextAlign_t align = ALIGN_LEFT, bool centerVertical = false )
	{
		if ( !surface || !text || !text[0] )
			return;
		vgui::HFont font = coreFont;
		if ( font == vgui::INVALID_FONT )
			font = vgui::scheme()->GetIScheme( scheme )->GetFont( "Default" );

		int w = 0, h = 0;
		surface->GetTextSize( font, text, w, h );
		int tx = x;
		if ( align == ALIGN_CENTER )
			tx -= w / 2;
		else if ( align == ALIGN_RIGHT )
			tx -= w;
		const int ty = centerVertical ? ( y - h / 2 ) : y;
		const int len = V_wcslen( text );

		if ( glowFont != vgui::INVALID_FONT )
		{
			surface->DrawSetTextFont( glowFont );
			surface->DrawSetTextColor( glowColor );
			surface->DrawSetTextPos( tx, ty );
			surface->DrawPrintText( text, len );
		}
		surface->DrawSetTextFont( font );
		surface->DrawSetTextColor( coreColor );
		surface->DrawSetTextPos( tx, ty );
		surface->DrawPrintText( text, len );
	}

	void BuildHexVerts( float cx, float cy, float radius, vgui::Vertex_t out[6] )
	{
		for ( int i = 0; i < 6; ++i )
		{
			const float angle = i * ( M_PI_F / 3.0f );
			out[i].Init( Vector2D( cx + cosf( angle ) * radius, cy + sinf( angle ) * radius ), Vector2D( 0.5f, 0.5f ) );
		}
	}

	void DrawFilledHex( vgui::ISurface *surface, float cx, float cy, float radius, const Color &color )
	{
		if ( s_holo.whiteTexId < 0 )
			return;
		vgui::Vertex_t verts[6];
		BuildHexVerts( cx, cy, radius, verts );
		surface->DrawSetTexture( s_holo.whiteTexId );
		surface->DrawSetColor( color );
		surface->DrawTexturedPolygon( 6, verts, true );
	}

	void DrawHexRing( vgui::ISurface *surface, float cx, float cy, float outerR, float innerR, const Color &color )
	{
		if ( s_holo.whiteTexId < 0 || outerR <= innerR )
			return;
		vgui::Vertex_t outerV[6], innerV[6];
		BuildHexVerts( cx, cy, outerR, outerV );
		BuildHexVerts( cx, cy, innerR, innerV );
		surface->DrawSetTexture( s_holo.whiteTexId );
		surface->DrawSetColor( color );
		for ( int i = 0; i < 6; ++i )
		{
			const int next = ( i + 1 ) % 6;
			vgui::Vertex_t quad[4] = { outerV[i], outerV[next], innerV[next], innerV[i] };
			surface->DrawTexturedPolygon( 4, quad, true );
		}
	}

	void DrawGlowRect( vgui::ISurface *surface, int x0, int y0, int x1, int y1,
		const Color &coreColor, const Color &glowColor )
	{
		surface->DrawSetColor( glowColor );
		surface->DrawFilledRect( x0 - 2, y0 - 2, x1 + 2, y1 + 2 );
		surface->DrawSetColor( coreColor );
		surface->DrawFilledRect( x0, y0, x1, y1 );
	}

	void DrawSegmentedBarH( vgui::ISurface *surface, int x, int y, int width, int height,
		int segments, float fraction, const Color &fillCore, const Color &fillGlow, const Color &emptyColor )
	{
		if ( segments <= 0 || width <= 0 || height <= 0 )
			return;
		const int gap = 3;
		const float segW = static_cast<float>( width - gap * ( segments - 1 ) ) / static_cast<float>( segments );
		const float filled = clamp( fraction, 0.0f, 1.0f ) * static_cast<float>( segments );
		for ( int i = 0; i < segments; ++i )
		{
			const int sx0 = x + static_cast<int>( i * ( segW + gap ) + 0.5f );
			const int sx1 = x + static_cast<int>( ( i + 1 ) * segW + i * gap + 0.5f );
			if ( static_cast<float>( i ) + 0.15f < filled )
			{
				DrawGlowRect( surface, sx0, y, sx1, y + height, fillCore, fillGlow );
			}
			else
			{
				surface->DrawSetColor( emptyColor );
				surface->DrawFilledRect( sx0, y, sx1, y + height );
			}
		}
	}

	void DrawSegmentedBarV( vgui::ISurface *surface, int x, int y, int width, int height,
		int segments, float fraction, const Color &fillCore, const Color &fillGlow, const Color &emptyColor )
	{
		if ( segments <= 0 || width <= 0 || height <= 0 )
			return;
		const int gap = 3;
		const float segH = static_cast<float>( height - gap * ( segments - 1 ) ) / static_cast<float>( segments );
		const float filled = clamp( fraction, 0.0f, 1.0f ) * static_cast<float>( segments );
		for ( int i = 0; i < segments; ++i )
		{
			// Fill from bottom (i = 0) upward (i = segments - 1)
			const int inv = segments - 1 - i;
			const int sy0 = y + static_cast<int>( inv * ( segH + gap ) + 0.5f );
			const int sy1 = y + static_cast<int>( ( inv + 1 ) * segH + inv * gap + 0.5f );
			if ( static_cast<float>( i ) + 0.12f < filled )
			{
				DrawGlowRect( surface, x, sy0, x + width, sy1, fillCore, fillGlow );
			}
			else
			{
				surface->DrawSetColor( emptyColor );
				surface->DrawFilledRect( x, sy0, x + width, sy1 );
			}
		}
	}

	void DrawHealthCrossGlyph( vgui::ISurface *surface, int cx, int cy, int halfSize, const Color &core, const Color &glow )
	{
		const int thick = MAX( 2, halfSize / 3 );
		DrawGlowRect( surface, cx - thick, cy - halfSize, cx + thick, cy + halfSize, core, glow );
		DrawGlowRect( surface, cx - halfSize, cy - thick, cx + halfSize, cy + thick, core, glow );
	}

	// Clean geometric open-palm icon for the center honeycomb "Empty Hands" slot
	void DrawEmptyHandGlyph( vgui::ISurface *surface, int cx, int cy, const Color &core, const Color &glow )
	{
		// Palm base
		DrawGlowRect( surface, cx - 10, cy - 1, cx + 10, cy + 12, core, glow );
		// Thumb extending left-up
		DrawGlowRect( surface, cx - 16, cy - 3, cx - 11, cy + 6, core, glow );
		// Four splayed fingers extending upward
		DrawGlowRect( surface, cx - 10, cy - 14, cx - 6, cy - 2, core, glow );
		DrawGlowRect( surface, cx - 4,  cy - 17, cx + 0, cy - 2, core, glow );
		DrawGlowRect( surface, cx + 2,  cy - 16, cx + 6, cy - 2, core, glow );
		DrawGlowRect( surface, cx + 8,  cy - 12, cx + 11, cy - 2, core, glow );
	}

	struct AmmoStatus
	{
		int clip;
		int maxClip;
		int reserve;
		int capacity;
		bool energy;
		bool needsRack;
		bool urgentCue;
		const wchar_t *statusCue;
	};

	AmmoStatus ReadAmmo( C_BasePlayer &player, C_BaseCombatWeapon &weapon )
	{
		const char *name = weapon.GetName();
		const bool energy = !Q_stricmp( name, "weapon_pulsepistol" );
		const bool secondary = !Q_stricmp( name, "weapon_slam" );
		const bool physicalRPG = !Q_stricmp( name, "weapon_rpg" ) && EZ2VR_CanSelectEmptyMagazineWeapon( &weapon );
		const int type = secondary ? weapon.GetSecondaryAmmoType() : weapon.GetPrimaryAmmoType();
		const int clip = physicalRPG ? ( EZ2VR_IsRocketLoaded( &weapon ) ? 1 : 0 ) : ( secondary ? -1 : weapon.Clip1() );
		const int maxClip = physicalRPG ? 1 : ( secondary ? 0 : MAX( 0, weapon.GetMaxClip1() ) );
		const int reserve = type >= 0 ? player.GetAmmoCount( type ) : -1;
		const int physState = weapon.GetVRPhysState();
		const auto *magProfile = EZ2VR_FindMagazineProfile( name );
		const auto *vrCfg = CBaseVRWeapon::FindVRWeaponConfig( name );

		const bool physActive = ( physState & EZ2VR_PHYS_ACTIVE ) != 0;
		const int travelByte = physState & EZ2VR_PHYS_TRAVEL_MASK;
		const bool magPresent = ( physState & EZ2VR_PHYS_MAG_PRESENT ) != 0;
		const bool chambered = ( physState & EZ2VR_PHYS_CHAMBERED ) != 0;
		const bool slideLocked = ( physState & EZ2VR_PHYS_SLIDE_LOCKED ) != 0;
		const bool needsTwoHand = ( physState & EZ2VR_PHYS_NEEDS_2H ) != 0;

		const bool physNeedsRack = magProfile && magProfile->requiresRack && physActive && !chambered &&
			( energy ? clip < EZ2VR_PULSE_SHOT_COST : clip > 0 );
		const int pistol = EZ2VR_GetPistolDisplay( &weapon );
		const bool needsRack = physNeedsRack ||
			( energy ? EZ2VR_CanSelectEmptyMagazineWeapon( &weapon ) && clip < EZ2VR_PULSE_SHOT_COST :
				( pistol & EZ2VR_PISTOL_PHYSICAL ) != 0 && ( pistol & EZ2VR_PISTOL_CHAMBERED ) == 0 && clip > 0 );

		const wchar_t *cue = nullptr;
		bool urgent = false;

		if ( physActive )
		{
			if ( needsTwoHand )
			{
				cue = L"2-HAND GRIP";
				urgent = true;
			}
			else if ( !Q_stricmp( name, "weapon_crossbow" ) )
			{
				if ( travelByte < 200 )
				{
					cue = L"PULL";
					urgent = true;
				}
				else if ( clip <= 0 )
				{
					cue = L"LOAD BOLT";
					urgent = true;
				}
			}
			else if ( !Q_stricmp( name, "weapon_shotgun" ) )
			{
				if ( slideLocked && clip > 0 )
				{
					cue = L"PUMP FWD";
					urgent = true;
				}
				else if ( clip <= 0 )
				{
					cue = L"LOAD SHELL";
					urgent = true;
				}
				else if ( !chambered )
				{
					cue = L"PUMP BACK";
					urgent = true;
				}
			}
			else if ( !Q_stricmp( name, "weapon_357" ) )
			{
				const bool cylOpen = travelByte > 128;
				if ( cylOpen )
				{
					if ( magPresent && clip <= 0 )
					{
						cue = L"TILT UP";
						urgent = true;
					}
					else if ( clip < MAX( 1, maxClip ) )
					{
						cue = magPresent ? L"TILT / LOAD" : L"LOAD";
						urgent = true;
					}
					else
					{
						cue = L"FLICK SHUT";
						urgent = false;
					}
				}
				else if ( clip <= 0 )
				{
					cue = L"OPEN [A]";
					urgent = true;
				}
			}
			else if ( energy )
			{
				if ( clip < EZ2VR_PULSE_SHOT_COST )
				{
					cue = L"RACK RECHARGE";
					urgent = true;
				}
			}
			else if ( !Q_stricmp( name, "weapon_rpg" ) )
			{
				if ( clip <= 0 )
				{
					cue = L"LOAD ROCKET";
					urgent = true;
				}
			}
			else if ( vrCfg && vrCfg->bHasPinPrime )
			{
				if ( reserve > 0 )
				{
					cue = chambered ? L"THROW!" : L"PULL PIN";
					urgent = chambered;
				}
			}
			else if ( vrCfg && vrCfg->bHasCoverFlip )
			{
				if ( reserve > 0 )
				{
					cue = chambered ? L"PRESS WALL" : L"FLIP COVER";
					urgent = chambered;
				}
			}
			else if ( !Q_stricmp( name, "weapon_ar2_proto" ) )
			{
				if ( !magPresent )
				{
					cue = L"INSERT CELL";
					urgent = true;
				}
				else if ( clip <= 0 )
				{
					cue = L"EJECT [A]";
					urgent = true;
				}
				else if ( !chambered )
				{
					cue = L"CYCLE VENT";
					urgent = true;
				}
			}
			else if ( !Q_stricmp( name, "weapon_ar2" ) )
			{
				if ( !magPresent )
				{
					cue = L"INSERT CELL";
					urgent = true;
				}
				else if ( clip <= 0 )
				{
					cue = L"EJECT [A]";
					urgent = true;
				}
			}
			else if ( !Q_stricmp( name, "weapon_smg2" ) )
			{
				if ( !magPresent )
				{
					cue = L"INSERT MAG";
					urgent = true;
				}
				else if ( clip <= 0 )
				{
					cue = L"EJECT [A]";
					urgent = true;
				}
				else if ( slideLocked )
				{
					cue = L"HK SLAP";
					urgent = true;
				}
				else if ( !chambered )
				{
					cue = L"PULL BOLT";
					urgent = true;
				}
			}
			else if ( !Q_stricmp( name, "weapon_smg1" ) )
			{
				if ( !magPresent )
				{
					cue = L"INSERT MAG";
					urgent = true;
				}
				else if ( clip <= 0 )
				{
					cue = L"EJECT [A]";
					urgent = true;
				}
				else if ( slideLocked )
				{
					cue = L"BOLT / [A]";
					urgent = true;
				}
				else if ( !chambered )
				{
					cue = L"PULL BOLT";
					urgent = true;
				}
			}
			else if ( !Q_stricmp( name, "weapon_pistol" ) )
			{
				if ( !magPresent )
				{
					cue = L"INSERT MAG";
					urgent = true;
				}
				else if ( clip <= 0 )
				{
					cue = L"EJECT [A]";
					urgent = true;
				}
				else if ( slideLocked )
				{
					cue = L"RACK / [A]";
					urgent = true;
				}
				else if ( !chambered )
				{
					cue = L"RACK SLIDE";
					urgent = true;
				}
			}
			else if ( needsRack )
			{
				cue = L"RACK";
				urgent = true;
			}
		}
		else if ( needsRack )
		{
			cue = energy ? L"RACK RECHARGE" : L"RACK SLIDE";
			urgent = true;
		}

		return { clip, maxClip, reserve, energy ? MAX( 50, maxClip ) : 0, energy, needsRack, urgent, cue };
	}

	class CSpatialHudPanel : public vgui::Panel
	{
	public:
		explicit CSpatialHudPanel( bool wrist )
			: BaseClass( nullptr, wrist ? "EZ2VRWrist" : "EZ2VRAmmo" ), m_wrist( wrist )
		{
			SetSize( wrist ? kWristWide : kAmmoWide, wrist ? kWristTall : kAmmoTall );
			SetPaintBackgroundEnabled( false );
			SetPaintBorderEnabled( false );
			SetMouseInputEnabled( false );
			SetKeyBoardInputEnabled( false );
		}

		void SetVitals( int health, int armor, int aux, int squadCount = 0, int squadMedics = 0,
			bool squadFollowing = true, const wchar_t *squadCue = nullptr, bool squadUrgent = false,
			bool nvgActive = false )
		{
			m_health = health;
			m_armor = armor;
			m_aux = aux;
			m_squadCount = squadCount;
			m_squadMedics = squadMedics;
			m_squadFollowing = squadFollowing;
			m_squadCue = squadCue;
			m_squadUrgent = squadUrgent;
			m_nvgActive = nvgActive;
		}

		void SetAmmo( const AmmoStatus &ammo ) { m_ammo = ammo; }

		void Paint() override
		{
			vgui::ISurface *surface = vgui::surface();
			if ( !surface )
				return;
			s_holo.Ensure();

			if ( m_wrist )
				PaintWrist( surface );
			else
				PaintWeaponAmmo( surface );
		}

	private:
		DECLARE_CLASS_SIMPLE( CSpatialHudPanel, vgui::Panel );

		void PaintWrist( vgui::ISurface *surface )
		{
			const vgui::HScheme scheme = GetScheme();
			const float pulse = 0.72f + 0.28f * sinf( gpGlobals->curtime * 7.5f );

			// Row 1: Frameless glowing Health cross + giant numeral + 10-segment Combine Red bar
			const bool lowHealth = m_health <= 25;
			const Color hpCore = lowHealth
				? Color( 255, static_cast<int>( 95 * pulse ), static_cast<int>( 65 * pulse ), 255 )
				: kRedBright;
			const Color hpBar = lowHealth ? kWarnBright : kRedPrimary;
			const Color hpGlow = lowHealth ? kWarnGlow : kRedGlow;

			DrawHealthCrossGlyph( surface, 22, 34, 11, hpBar, hpGlow );
			wchar_t text[24];
			V_swprintf_safe( text, L"%d", MAX( 0, m_health ) );
			DrawGlowText( surface, scheme, 44, 34, text, s_holo.fontMed, s_holo.fontMedGlow,
				hpCore, hpGlow, ALIGN_LEFT, true );
			DrawSegmentedBarH( surface, 126, 26, 102, 16, 10, m_health / 100.0f, hpBar, hpGlow, kRedDim );

			// Row 2: Frameless glowing Hex Shield glyph + Suit/Armor numeral + 10-segment bar
			DrawHexRing( surface, 22.0f, 84.0f, 11.5f, 7.5f, kSuitAccent );
			DrawFilledHex( surface, 22.0f, 84.0f, 5.0f, kSuitGlow );
			V_swprintf_safe( text, L"%d", MAX( 0, m_armor ) );
			DrawGlowText( surface, scheme, 44, 84, text, s_holo.fontSub, s_holo.fontSubGlow,
				kSuitAccent, kSuitGlow, ALIGN_LEFT, true );
			DrawSegmentedBarH( surface, 126, 78, 102, 12, 10, m_armor / 100.0f, kSuitAccent, kSuitGlow, kRedDim );

			// Row 3: Aux Power bar + glowing NVG optic badge when Combine Red NVG is active
			const int auxAlpha = m_aux < 100 ? 245 : 105;
			const Color auxCore( 255, 146, 88, auxAlpha );
			const Color auxGlow( 255, 86, 36, m_aux < 100 ? 125 : 42 );
			DrawGlowText( surface, scheme, 12, 124, L"AUX", s_holo.fontSmall, s_holo.fontSmallGlow,
				auxCore, auxGlow, ALIGN_LEFT, true );
			const int auxBarW = m_nvgActive ? 124 : 172;
			DrawSegmentedBarH( surface, 56, 119, auxBarW, 10, m_nvgActive ? 9 : 12, m_aux / 100.0f, auxCore, auxGlow,
				Color( 110, 26, 22, m_aux < 100 ? 105 : 45 ) );
			if ( m_nvgActive )
			{
				const Color nvgCore( 255, static_cast<int>( 92 + 56 * pulse ), static_cast<int>( 82 + 44 * pulse ), 255 );
				DrawGlowText( surface, scheme, kWristWide - 12, 124, L"NVG", s_holo.fontSmall, s_holo.fontSmallGlow,
					nvgCore, kRedGlow, ALIGN_RIGHT, true );
			}

			// Row 4: Combine Squad status & live VR Squad Command cue (frameless, hidden when solo & idle)
			if ( m_squadCue && m_squadCue[0] )
			{
				const Color cueCore = m_squadUrgent
					? Color( 255, static_cast<int>( 165 + 75 * pulse ), static_cast<int>( 95 + 65 * pulse ), 255 )
					: kRedBright;
				const Color cueGlow = m_squadUrgent ? kWarnGlow : kRedGlow;
				DrawGlowRect( surface, 12, 174, kWristWide - 12, 176, m_squadUrgent ? kWarnBright : kRedPrimary, cueGlow );
				DrawGlowText( surface, scheme, 12, 158, m_squadCue, s_holo.fontSmall, s_holo.fontSmallGlow,
					cueCore, cueGlow, ALIGN_LEFT, true );
			}
			else if ( m_squadCount > 0 )
			{
				const int pips = clamp( m_squadCount, 1, 6 );
				const Color pipCore = m_squadFollowing ? kRedPrimary : kWarnBright;
				const Color pipGlow = m_squadFollowing ? kRedGlow : kWarnGlow;
				for ( int i = 0; i < pips; ++i )
				{
					const int px = 14 + i * 18;
					if ( i < m_squadMedics )
						DrawHealthCrossGlyph( surface, px + 5, 158, 6, kRedBright, kRedGlow );
					else
						DrawGlowRect( surface, px, 152, px + 11, 164, pipCore, pipGlow );
				}
				const wchar_t *modeText = m_squadFollowing ? L"FOLLOW" : L"HOLD";
				DrawGlowText( surface, scheme, kWristWide - 12, 158, modeText,
					s_holo.fontSmall, s_holo.fontSmallGlow,
					m_squadFollowing ? kRedBright : kWarnBright, pipGlow, ALIGN_RIGHT, true );
			}
		}

		void PaintWeaponAmmo( vgui::ISurface *surface )
		{
			const vgui::HScheme scheme = GetScheme();
			const float pulse = 0.72f + 0.28f * sinf( gpGlobals->curtime * 8.0f );

			// Compute vertical fill bar ratio (frameless glowing gauge matching reference image 2)
			float fillRatio = 0.0f;
			int segments = 8;
			if ( m_ammo.energy && m_ammo.capacity > 0 )
			{
				fillRatio = static_cast<float>( m_ammo.clip ) / static_cast<float>( m_ammo.capacity );
				segments = 5;
			}
			else if ( m_ammo.clip >= 0 )
			{
				const int denom = MAX( 1, m_ammo.maxClip );
				fillRatio = static_cast<float>( m_ammo.clip ) / static_cast<float>( denom );
				segments = clamp( denom, 1, 8 );
			}
			else if ( m_ammo.reserve > 0 )
			{
				fillRatio = 1.0f;
				segments = clamp( m_ammo.reserve, 1, 5 );
			}

			const bool lowAmmo = ( m_ammo.energy ? m_ammo.clip < EZ2VR_PULSE_SHOT_COST
				: ( m_ammo.clip >= 0 ? m_ammo.clip == 0 : m_ammo.reserve <= 0 ) );
			const Color barCore = lowAmmo ? kWarnBright : kRedPrimary;
			const Color barGlow = lowAmmo ? kWarnGlow : kRedGlow;

			// Left vertical glowing fill bar (pure hologram, NO opaque box!)
			DrawSegmentedBarV( surface, 26, 14, 14, 84, segments, fillRatio, barCore, barGlow, kRedDim );

			// Giant glowing primary clip numeral + tucked glowing reserve numeral beside/below
			wchar_t mainText[24] = {};
			wchar_t subText[24] = {};
			if ( m_ammo.energy && m_ammo.capacity > 0 )
			{
				V_swprintf_safe( mainText, L"%d", MAX( 0, m_ammo.clip ) );
				V_swprintf_safe( subText, L"CHG" );
			}
			else if ( m_ammo.clip >= 0 )
			{
				V_swprintf_safe( mainText, L"%d", m_ammo.clip );
				if ( m_ammo.reserve >= 0 )
					V_swprintf_safe( subText, L"%d", m_ammo.reserve );
			}
			else if ( m_ammo.reserve >= 0 )
			{
				V_swprintf_safe( mainText, L"%d", m_ammo.reserve );
			}

			const Color numCore = lowAmmo
				? Color( 255, static_cast<int>( 140 * pulse ), static_cast<int>( 80 * pulse ), 255 )
				: kRedBright;
			const Color numGlow = lowAmmo ? kWarnGlow : kRedGlow;

			DrawGlowText( surface, scheme, 56, 46, mainText, s_holo.fontHuge, s_holo.fontHugeGlow,
				numCore, numGlow, ALIGN_LEFT, true );

			if ( subText[0] )
			{
				DrawGlowText( surface, scheme, 58, 92, subText, s_holo.fontSub, s_holo.fontSubGlow,
					kRedSub, kRedGlow, ALIGN_LEFT, true );
			}

			// Bottom frameless glowing interactive VR action instruction (e.g. PULL, PUMP BACK, HK SLAP, TILT UP)
			if ( m_ammo.statusCue && m_ammo.statusCue[0] )
			{
				const Color cueCore = m_ammo.urgentCue
					? Color( 255, static_cast<int>( 175 + 70 * pulse ), static_cast<int>( 120 + 60 * pulse ), 255 )
					: kRedBright;
				const Color cueGlow = m_ammo.urgentCue ? kWarnGlow : kRedGlow;
				const Color lineCore = m_ammo.urgentCue ? kWarnBright : kRedPrimary;

				// Thin glowing holographic accent bar under cue (keeps frameless silhouette!)
				DrawGlowRect( surface, 24, 146, kAmmoWide - 20, 149, lineCore, cueGlow );
				DrawGlowText( surface, scheme, 26, 128, m_ammo.statusCue, s_holo.fontCue, s_holo.fontCueGlow,
					cueCore, cueGlow, ALIGN_LEFT, true );
			}
		}

		const bool m_wrist;
		int m_health = 0, m_armor = 0, m_aux = 0;
		int m_squadCount = 0, m_squadMedics = 0;
		bool m_squadFollowing = true;
		const wchar_t *m_squadCue = nullptr;
		bool m_squadUrgent = false;
		bool m_nvgActive = false;
		AmmoStatus m_ammo = {};
	};

	CSpatialHudPanel *s_wrist = nullptr;
	CSpatialHudPanel *s_ammo = nullptr;
	int s_armor = 0;

	// Stationary, body-locked VR Waist-Belt Ammo Pouch (freezes when looking down or reaching into it!)
	constexpr int kPouchLabelWide = 160;
	constexpr int kPouchLabelTall = 76;
	constexpr float kPouchLabelWorldWidth = 4.2f;
	constexpr float kPouchGrabVisualRadius = 13.0f;

	class CPouchLabelPanel : public vgui::Panel
	{
	public:
		CPouchLabelPanel() : BaseClass( nullptr, "EZ2VRPouchLabel" )
		{
			SetSize( kPouchLabelWide, kPouchLabelTall );
			SetPaintBackgroundEnabled( false );
			SetPaintBorderEnabled( false );
			SetMouseInputEnabled( false );
			SetKeyBoardInputEnabled( false );
		}

		void SetPouchState( int reserve, bool handInside, const wchar_t *typeLabel )
		{
			m_reserve = reserve;
			m_handInside = handInside;
			m_typeLabel = typeLabel ? typeLabel : L"AMMO";
		}

		void Paint() override
		{
			vgui::ISurface *surface = vgui::surface();
			if ( !surface )
				return;
			s_holo.Ensure();
			const vgui::HScheme scheme = GetScheme();
			const float pulse = 0.78f + 0.22f * sinf( gpGlobals->curtime * 7.5f );
			const bool empty = m_reserve <= 0;

			const Color titleCore = empty ? Color( 185, 58, 52, 190 )
				: ( m_handInside ? Color( 255, 245, 210, 255 ) : kRedBright );
			const Color titleGlow = empty ? kRedDim : ( m_handInside ? kWarnGlow : kRedGlow );
			const Color barCol = empty ? kRedDim
				: ( m_handInside ? Color( 255, static_cast<int>( 170 + 60 * pulse ), 64, 255 ) : kRedPrimary );

			// Frameless holographic AMMO title + subtle underline + live reserve count / GRAB cue
			DrawGlowText( surface, scheme, kPouchLabelWide / 2, 18, m_typeLabel,
				s_holo.fontCue, s_holo.fontCueGlow, titleCore, titleGlow, ALIGN_CENTER, true );
			DrawGlowRect( surface, 24, 34, kPouchLabelWide - 24, 37, barCol, titleGlow );

			wchar_t sub[32];
			if ( empty )
				V_swprintf_safe( sub, L"EMPTY" );
			else if ( m_handInside )
				V_swprintf_safe( sub, L"GRAB (%d)", m_reserve );
			else
				V_swprintf_safe( sub, L"%d", m_reserve );

			DrawGlowText( surface, scheme, kPouchLabelWide / 2, 54, sub,
				m_handInside ? s_holo.fontCue : s_holo.fontSub,
				m_handInside ? s_holo.fontCueGlow : s_holo.fontSubGlow,
				empty ? Color( 180, 56, 48, 175 ) : ( m_handInside ? kWarnBright : kRedSub ),
				titleGlow, ALIGN_CENTER, true );
		}

	private:
		DECLARE_CLASS_SIMPLE( CPouchLabelPanel, vgui::Panel );
		int m_reserve = 0;
		bool m_handInside = false;
		const wchar_t *m_typeLabel = L"AMMO";
	};

	CPouchLabelPanel *s_pouchPanel = nullptr;

	struct StationaryPouchState
	{
		bool initialized = false;
		bool valid = false;
		int updateFrame = -1;
		Vector torsoOrigin = vec3_origin;
		float torsoYaw = 0.0f;
		float prevBodyYaw = 0.0f;
		Vector worldPos = vec3_origin;
		bool prevHandInside = false;
		CHandle<C_BaseAnimating> modelEntity;
		CRefCountedModelIndex modelIndex;

		void ReleaseModel()
		{
			if ( C_BaseAnimating *ent = modelEntity.Get() )
				ent->Release();
			modelEntity = nullptr;
			modelIndex.Set( -1 );
		}

		void Reset()
		{
			ReleaseModel();
			initialized = false;
			valid = false;
			updateFrame = -1;
			torsoOrigin.Init();
			torsoYaw = 0.0f;
			prevBodyYaw = 0.0f;
			worldPos.Init();
			prevHandInside = false;
		}
	};
	StationaryPouchState s_pouch;

	extern "C" int __cdecl EZ2VR_ReadPouchPosV1( float outPos[3] )
	{
		if ( !outPos || !s_pouch.valid || !s_pouch.worldPos.IsValid() )
			return 0;
		outPos[0] = s_pouch.worldPos.x;
		outPos[1] = s_pouch.worldPos.y;
		outPos[2] = s_pouch.worldPos.z;
		return 1;
	}

	void UpdateStationaryAmmoPouch( C_BaseHLPlayer *player )
	{
		if ( !player || !g_EZ2VRManager.IsEnabled() || !player->IsAlive() )
		{
			s_pouch.valid = false;
			return;
		}
		if ( s_pouch.updateFrame == gpGlobals->framecount )
			return;
		s_pouch.updateFrame = gpGlobals->framecount;

		const Vector &headPos = g_EZ2VRManager.GetHeadOrigin();
		const QAngle &headAng = g_EZ2VRManager.GetHeadAngles();
		const float bodyYaw = g_EZ2VRManager.GetBodyYaw();
		if ( !headPos.IsValid() )
		{
			s_pouch.valid = false;
			return;
		}

		const int offhandIdx = 1 - EZ2VR_WeaponHand();
		const matrix3x4_t *offhandMat = g_EZ2VRManager.GetHandWorld( offhandIdx );
		Vector offhandPos = vec3_origin;
		bool hasOffhand = false;
		if ( offhandMat )
		{
			MatrixGetColumn( *offhandMat, 3, offhandPos );
			hasOffhand = offhandPos.IsValid();
		}

		const float snapDelta = s_pouch.initialized ? AngleDiff( bodyYaw, s_pouch.prevBodyYaw ) : 0.0f;
		const float distFromTorso = s_pouch.initialized ? headPos.DistTo( s_pouch.torsoOrigin ) : 999.0f;
		if ( !s_pouch.initialized || distFromTorso > 42.0f )
		{
			s_pouch.torsoOrigin = headPos;
			s_pouch.torsoYaw = headAng.y;
			s_pouch.prevBodyYaw = bodyYaw;
			s_pouch.initialized = true;
		}
		else
		{
			// Always rotate cleanly with deliberate right-stick snap/smooth turn
			if ( fabsf( snapDelta ) > 0.01f )
				s_pouch.torsoYaw = AngleNormalize( s_pouch.torsoYaw + snapDelta );
			s_pouch.prevBodyYaw = bodyYaw;

			const bool lookingDown = ( headAng.x > 16.0f );
			const bool handNearPouch = s_pouch.valid && hasOffhand &&
				( offhandPos.DistToSqr( s_pouch.worldPos ) <= Square( 18.0f ) );
			const Vector horizDelta( headPos.x - s_pouch.torsoOrigin.x, headPos.y - s_pouch.torsoOrigin.y, 0.0f );
			const float horizDist = horizDelta.Length();

			// Keep pouch COMPLETELY STILL while looking down at it or reaching for it!
			// Only follow physical walking (> 4.5 in deadzone, or > 24 in safety catch-up)
			if ( ( !lookingDown && !handNearPouch && horizDist > 4.5f ) || horizDist > 24.0f )
			{
				const float deadzone = ( lookingDown || handNearPouch ) ? 24.0f : 4.5f;
				const Vector dir = horizDelta / MAX( 0.001f, horizDist );
				const float move = horizDist - deadzone;
				s_pouch.torsoOrigin.x += dir.x * move;
				s_pouch.torsoOrigin.y += dir.y * move;
			}
			// Follow vertical crouch/stand smoothly only when NOT tilting head down to inspect pouch
			const float dz = headPos.z - s_pouch.torsoOrigin.z;
			if ( ( !lookingDown && !handNearPouch && fabsf( dz ) > 3.0f ) || fabsf( dz ) > 18.0f )
			{
				const float zDead = ( lookingDown || handNearPouch ) ? 18.0f : 3.0f;
				s_pouch.torsoOrigin.z += ( dz > 0.0f ) ? ( dz - zDead ) : ( dz + zDead );
			}
			// Huge +-55 deg torso yaw deadzone: glancing around NEVER makes the pouch run away!
			if ( !lookingDown && !handNearPouch )
			{
				const float yawDiff = AngleDiff( headAng.y, s_pouch.torsoYaw );
				constexpr float kYawDeadzone = 55.0f;
				if ( fabsf( yawDiff ) > kYawDeadzone )
				{
					const float excess = ( yawDiff > 0.0f ) ? ( yawDiff - kYawDeadzone ) : ( yawDiff + kYawDeadzone );
					s_pouch.torsoYaw = AngleNormalize( s_pouch.torsoYaw + excess );
				}
			}
		}

		Vector torsoFwd, torsoRight;
		AngleVectors( QAngle( 0.0f, s_pouch.torsoYaw, 0.0f ), &torsoFwd, &torsoRight, nullptr );
		const float sideSign = ( EZ2VR_WeaponHand() == HAND_LEFT ) ? 1.0f : -1.0f; // Off-hand side
		s_pouch.worldPos = s_pouch.torsoOrigin
			+ torsoFwd * ez2vr_belt_forward.GetFloat()
			+ torsoRight * ( sideSign * ez2vr_belt_side.GetFloat() )
			- Vector( 0.0f, 0.0f, ez2vr_belt_down.GetFloat() );
		s_pouch.valid = s_pouch.worldPos.IsValid();
	}

	const wchar_t *PouchAmmoLabelForWeapon( const EZ2VR_MagazineProfile *profile )
	{
		if ( !profile )
			return L"AMMO";
		switch ( profile->kind )
		{
		case EZ2VR_MAG_SHOTGUN:  return L"AMMO SHELLS";
		case EZ2VR_MAG_CROSSBOW: return L"AMMO BOLTS";
		case EZ2VR_MAG_RPG:      return L"AMMO ROCKETS";
		case EZ2VR_MAG_357:      return L"AMMO LOADER";
		case EZ2VR_MAG_AR2:      return L"AMMO CELLS";
		default:                 return L"AMMO POUCH";
		}
	}

	void DrawStationaryAmmoPouch( C_BaseHLPlayer *player )
	{
		UpdateStationaryAmmoPouch( player );
		if ( !s_pouch.valid || !ez2vr_pouch_visible.GetBool() )
			return;

		C_BaseCombatWeapon *weapon = player->GetActiveWeapon();
		const EZ2VR_MagazineProfile *magProfile = weapon ? EZ2VR_FindMagazineProfile( weapon->GetName() ) : nullptr;
		if ( !magProfile || !magProfile->model )
		{
			s_pouch.prevHandInside = false;
			return;
		}

		const int ammoType = weapon->GetPrimaryAmmoType();
		const int reserve = ammoType >= 0 ? player->GetAmmoCount( ammoType ) : 0;
		const int offhandIdx = 1 - EZ2VR_WeaponHand();
		const matrix3x4_t *offhandMat = g_EZ2VRManager.GetHandWorld( offhandIdx );
		bool handInside = false;
		if ( offhandMat )
		{
			Vector offPos;
			MatrixGetColumn( *offhandMat, 3, offPos );
			handInside = offPos.IsValid() && offPos.DistToSqr( s_pouch.worldPos ) <= Square( kPouchGrabVisualRadius );
		}
		if ( handInside && !s_pouch.prevHandInside && reserve > 0 )
		{
			// Crisp tactile buzz when off-hand enters the stationary AMMO pouch!
			g_EZ2VRManager.TriggerHaptic( offhandIdx, 0.028f, 165.0f, 0.34f );
		}
		s_pouch.prevHandInside = handInside;

		// Draw curved 3D Combine waist-belt arc around the player's hip line so the pouch visibly sits ON a belt!
		Vector fwd, right;
		AngleVectors( QAngle( 0.0f, s_pouch.torsoYaw, 0.0f ), &fwd, &right, nullptr );
		const Vector up( 0.0f, 0.0f, 1.0f );
		const float sideSign = ( EZ2VR_WeaponHand() == HAND_LEFT ) ? 1.0f : -1.0f;
		const Vector waistCenter = s_pouch.torsoOrigin - up * ez2vr_belt_down.GetFloat();
		const float beltRx = MAX( 4.0f, ez2vr_belt_forward.GetFloat() + 4.8f );
		const float beltRy = MAX( 6.0f, ez2vr_belt_side.GetFloat() + 0.6f );
		const Color beltUpper( 165, 36, 32, 165 );
		const Color beltLower( 110, 22, 20, 145 );
		const Color buckleCol( 255, 78, 56, 220 );
		constexpr int kBeltSegs = 14;
		for ( int s = 0; s < kBeltSegs; ++s )
		{
			const float a0 = DEG2RAD( -95.0f + ( 190.0f * s ) / kBeltSegs );
			const float a1 = DEG2RAD( -95.0f + ( 190.0f * ( s + 1 ) ) / kBeltSegs );
			const Vector p0 = waistCenter + fwd * ( cosf( a0 ) * beltRx ) + right * ( sinf( a0 ) * beltRy );
			const Vector p1 = waistCenter + fwd * ( cosf( a1 ) * beltRx ) + right * ( sinf( a1 ) * beltRy );
			RenderLine( p0 + up * 0.85f, p1 + up * 0.85f, beltUpper, true );
			RenderLine( p0 - up * 0.85f, p1 - up * 0.85f, beltLower, true );
		}
		// Front center Combine tactical belt buckle accent
		const Vector buckleCenter = waistCenter + fwd * beltRx;
		RenderLine( buckleCenter - right * 1.4f + up * 1.1f, buckleCenter + right * 1.4f + up * 1.1f, buckleCol, true );
		RenderLine( buckleCenter - right * 1.4f - up * 1.1f, buckleCenter + right * 1.4f - up * 1.1f, buckleCol, true );
		RenderLine( buckleCenter - right * 1.4f - up * 1.1f, buckleCenter - right * 1.4f + up * 1.1f, buckleCol, true );
		RenderLine( buckleCenter + right * 1.4f - up * 1.1f, buckleCenter + right * 1.4f + up * 1.1f, buckleCol, true );

		// Render solid 3D Combine Belt Ammo Pouch model (models/vr_weapons/vr_belt_pouch.mdl) angled naturally on hip!
		const Vector c = s_pouch.worldPos;
		const float pouchYaw = AngleNormalize( s_pouch.torsoYaw - sideSign * 64.0f );
		const bool empty = ( reserve <= 0 );
		bool drew3DPouch = false;
		static const char kBeltPouchModel[] = "models/vr_weapons/vr_belt_pouch.mdl";
		if ( filesystem->FileExists( kBeltPouchModel, "GAME" ) )
		{
			int idx = s_pouch.modelIndex.Get();
			if ( idx == -1 )
			{
				idx = modelinfo->GetModelIndex( kBeltPouchModel );
				if ( idx == -1 )
					idx = modelinfo->RegisterDynamicModel( kBeltPouchModel, true );
				s_pouch.modelIndex.Set( idx );
			}
			if ( idx != -1 && !( IsDynamicModelIndex( idx ) && modelinfo->IsDynamicModelLoading( idx ) ) )
			{
				MDLCACHE_CRITICAL_SECTION();
				C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );
				const model_t *mdl = modelinfo->GetModel( idx );
				if ( mdl && modelinfo->GetStudiomodel( mdl ) )
				{
					C_BaseAnimating *ent = s_pouch.modelEntity.Get();
					if ( !ent )
					{
						ent = new C_BaseAnimating;
						if ( ent->InitializeAsClientEntityByIndex( idx, RENDER_GROUP_OTHER ) )
						{
							ent->AddEffects( EF_NODRAW );
							ent->DontRecordInTools();
							ent->SetSequence( 0 );
							s_pouch.modelEntity = ent;
						}
						else
						{
							ent->Release();
							ent = nullptr;
						}
					}
					if ( ent )
					{
						ent->SetAbsOrigin( c );
						ent->SetAbsAngles( QAngle( 0.0f, pouchYaw, 0.0f ) );
						ent->InvalidateBoneCache();
						float savedCol[3] = { 1, 1, 1 };
						render->GetColorModulation( savedCol );
						if ( handInside && !empty )
						{
							const float glow[3] = { 1.35f, 0.95f, 0.60f };
							render->SetColorModulation( glow );
						}
						else if ( empty )
						{
							const float dim[3] = { 0.55f, 0.45f, 0.45f };
							render->SetColorModulation( dim );
						}
						ent->DrawModel( STUDIO_RENDER );
						render->SetColorModulation( savedCol );
						drew3DPouch = true;
					}
				}
			}
		}

		// Subtle glowing rim highlight around the belt pouch opening (always visible in pitch dark!)
		const Color frameCol = empty ? Color( 130, 32, 28, 170 )
			: ( handInside ? Color( 255, 210, 76, 255 ) : Color( 255, 52, 44, 235 ) );
		Vector pFwd, pRight;
		AngleVectors( QAngle( 0.0f, pouchYaw, 0.0f ), &pFwd, &pRight, nullptr );
		const float hw = 2.25f;
		const float hd = 1.25f;
		const float hh = 2.15f;
		Vector t[4], b[4];
		const float sx[4] = { -1, 1, 1, -1 };
		const float sy[4] = { -1, -1, 1, 1 };
		for ( int i = 0; i < 4; ++i )
		{
			const Vector horiz = pRight * ( sx[i] * hw ) + pFwd * ( sy[i] * hd );
			t[i] = c + horiz + up * hh;
			b[i] = c + horiz - up * hh;
		}
		for ( int i = 0; i < 4; ++i )
		{
			const int j = ( i + 1 ) & 3;
			RenderLine( t[i], t[j], frameCol, true );
			if ( !drew3DPouch || handInside )
			{
				RenderLine( b[i], b[j], frameCol, true );
				RenderLine( b[i], t[i], frameCol, true );
			}
		}

		// Draw crisp billboarded holographic "AMMO POUCH" label neatly right above the belt pouch opening
		const Vector labelCenter = c + up * ( hh + 2.3f );
		if ( labelCenter.DistToSqr( g_EZ2VRManager.GetHeadOrigin() ) >= Square( 6.0f ) )
		{
			if ( !s_pouchPanel )
				s_pouchPanel = new CPouchLabelPanel;
			s_pouchPanel->SetPouchState( reserve, handInside, PouchAmmoLabelForWeapon( magProfile ) );

			Vector normal = g_EZ2VRManager.GetHeadOrigin() - labelCenter;
			VectorNormalize( normal );
			Vector lRight = CrossProduct( Vector( 0, 0, 1 ), normal );
			if ( VectorNormalize( lRight ) < 0.01f )
				lRight = right;
			const Vector lUp = CrossProduct( normal, lRight );
			const float worldH = kPouchLabelWorldWidth * s_pouchPanel->GetTall() / s_pouchPanel->GetWide();
			VMatrix panelToWorld;
			panelToWorld.Identity();
			panelToWorld.SetBasisVectors( lRight, lUp, normal );
			panelToWorld.SetTranslation( labelCenter - lRight * ( kPouchLabelWorldWidth * 0.5f ) + lUp * ( worldH * 0.5f ) );
			g_pMatSystemSurface->DrawPanelIn3DSpace( s_pouchPanel->GetVPanel(), panelToWorld,
				s_pouchPanel->GetWide(), s_pouchPanel->GetTall(), kPouchLabelWorldWidth, worldH );
		}
	}

	// VR Squad Command state (Hold Left X >= 0.22s to aim Combine tactical laser; release to Send/Recruit; Trigger or feet = Recall)
	enum VRSquadTarget_t { SQUAD_NONE = 0, SQUAD_SEND, SQUAD_TARGET_NPC, SQUAD_RECALL };
	bool s_xHeld = false;
	float s_xPressTime = 0.0f;
	bool s_squadActive = false;
	bool s_squadRecallFired = false;
	bool s_prevRecallTrigger = false;
	Vector s_squadRayOrigin = vec3_origin;
	Vector s_squadRayDir( 1.0f, 0.0f, 0.0f );
	Vector s_squadHitPos = vec3_origin;
	Vector s_squadHitNormal( 0.0f, 0.0f, 1.0f );
	bool s_squadHitValid = false;
	VRSquadTarget_t s_squadTarget = SQUAD_NONE;
	VRSquadTarget_t s_prevSquadTarget = SQUAD_NONE;
	float s_squadGestureStart = 0.0f;
	EZ2VR_SquadGesture_t s_squadPulseGesture = EZ2VR_GESTURE_NONE;
	float s_squadPulseStart = -10.0f;
	float s_squadPulseDuration = 0.0f;
	int s_squadPulseHand = 0;

	// Red Combine NVG Optical Visor & Dicyanin Filter Easter Egg state
	CMaterialReference s_nvgModulateMat;
	CMaterialReference s_nvgLiftMat;
	CMaterialReference s_nvgVignetteMat;
	CMaterialReference s_dicyaninMat;
	int s_nvgWorldFrame = -1;
	bool s_nvgWasActive = false;

	enum DicyaninBehavior_t
	{
		DICYANIN_STALK_APPROACH = 0, // Creeping / shambling toward player along the floor
		DICYANIN_CORNER_PEEK,        // Lurking at a dark corner or doorway edge, reacting when noticed
		DICYANIN_AMBUSH_BEHIND       // Quietly creeping up behind the player until they turn around
	};

	struct DicyaninModelEntry
	{
		const char *path;
		int weight;
		float moveSpeed;
		bool isErrorModel;
		bool isSmallParasite;
	};

	struct DicyaninGhostState
	{
		bool active = false;
		bool pendingLoad = false;
		CHandle<C_BaseAnimating> entity;
		CRefCountedModelIndex modelIndex;
		CUtlString modelPath;
		DicyaninBehavior_t behavior = DICYANIN_STALK_APPROACH;
		bool isErrorModel = false;
		bool isSmallParasite = false;
		bool spottedFreeze = false;
		bool hasBeenSeen = false;
		float moveSpeed = 42.0f;
		int walkSeq = 0;
		int idleSeq = 0;
		int creepySeq = 0;
		float animCycle = 0.0f;
		Vector origin = vec3_origin;
		Vector cornerEscapeDir = vec3_origin;
		QAngle angles = vec3_angle;
		float nextSpawnTime = 0.0f;
		float spawnTime = 0.0f;
		float lifetime = 7.5f;
		float stareTime = 0.0f;
		float vanishStart = -1.0f;
		float lastUpdateTime = -1.0f;
		float lastWeaponAttack = -1.0f;
		bool prevAttackButton = false;

		void DespawnEntity()
		{
			if ( C_BaseAnimating *ent = entity.Get() )
				ent->Release();
			entity = nullptr;
			active = false;
			pendingLoad = false;
			stareTime = 0.0f;
			vanishStart = -1.0f;
			hasBeenSeen = false;
			spottedFreeze = false;
			animCycle = 0.0f;
		}

		void ResetAll()
		{
			DespawnEntity();
			modelIndex.Set( -1 );
			modelPath.Clear();
			nextSpawnTime = 0.0f;
			lastUpdateTime = -1.0f;
			lastWeaponAttack = -1.0f;
			prevAttackButton = false;
		}
	};
	DicyaninGhostState s_dicyanin;

	bool IsVRNVGActive( C_BasePlayer *player )
	{
		return g_EZ2VRManager.IsEnabled()
			&& !g_EZ2VRManager.WantsSoftwareCursor()
			&& !engine->IsLevelMainMenuBackground()
			&& player && player->IsAlive()
			&& player->InFirstPersonView()
			&& !player->GetVehicle()
			&& render->GetViewEntity() == player->entindex()
			&& player->IsEffectActive( EF_DIMLIGHT );
	}

	void EnsureNVGMaterials()
	{
		if ( !s_nvgModulateMat.IsValid() )
		{
			// $mod2x = 1 amplifies light 2.0x (true Gen-3 Night Vision brightening + Combine Red phosphor!)
			KeyValues *kv = new KeyValues( "Modulate" );
			kv->SetString( "$basetexture", "vgui/white" );
			kv->SetInt( "$mod2x", 1 );
			kv->SetInt( "$ignorez", 1 );
			kv->SetString( "$color", "[1.0 0.24 0.18]" );
			s_nvgModulateMat.Init( materials->CreateMaterial( "__ez2vr_nvg_modulate2x", kv ) );
		}
		if ( !s_nvgLiftMat.IsValid() )
		{
			KeyValues *kv = new KeyValues( "UnlitGeneric" );
			kv->SetString( "$basetexture", "vgui/white" );
			kv->SetInt( "$additive", 1 );
			kv->SetInt( "$ignorez", 1 );
			kv->SetString( "$color", "[0.68 0.08 0.06]" );
			kv->SetFloat( "$alpha", 0.09f );
			s_nvgLiftMat.Init( materials->CreateMaterial( "__ez2vr_nvg_lift", kv ) );
		}
		if ( !s_nvgVignetteMat.IsValid() )
		{
			KeyValues *kv = new KeyValues( "UnlitGeneric" );
			kv->SetString( "$basetexture", "vgui/white" );
			kv->SetInt( "$translucent", 1 );
			kv->SetInt( "$ignorez", 1 );
			kv->SetString( "$color", "[0.04 0.005 0.005]" );
			kv->SetFloat( "$alpha", 0.26f );
			s_nvgVignetteMat.Init( materials->CreateMaterial( "__ez2vr_nvg_vignette", kv ) );
		}
		if ( !s_dicyaninMat.IsValid() )
		{
			KeyValues *kv = new KeyValues( "VertexLitGeneric" );
			kv->SetString( "$basetexture", "vgui/white" );
			kv->SetInt( "$model", 1 );
			kv->SetInt( "$translucent", 1 );
			kv->SetString( "$color2", "[0.03 0.005 0.015]" );
			kv->SetInt( "$selfillum", 1 );
			kv->SetString( "$selfillumtint", "[0.16 0.02 0.06]" );
			kv->SetInt( "$rimlight", 1 );
			kv->SetFloat( "$rimlightexponent", 1.35f );
			kv->SetFloat( "$rimlightboost", 7.2f );
			s_dicyaninMat.Init( materials->CreateMaterial( "__ez2vr_dicyanin_silhouette", kv ) );
		}
	}

	const DicyaninModelEntry *PickRandomDicyaninModel()
	{
		// EZ2 horror pool: predominantly undead/zombies/parasites (~80%),
		// uncommon Clone Cop (~12%), and rare G-Man / ERROR apparitions (~8%).
		static const DicyaninModelEntry kGhostPool[] =
		{
			// Undead & Zombies
			{ "models/zombie/classic.mdl",        14, 38.0f, false, false },
			{ "models/zombie/fast.mdl",           14, 62.0f, false, false },
			{ "models/zombie/poison.mdl",         10, 32.0f, false, false },
			{ "models/zombie/zombie_soldier.mdl", 12, 46.0f, false, false },
			{ "models/zombie/arbie.mdl",          10, 38.0f, false, false },
			{ "models/zombie/xenbie.mdl",         10, 40.0f, false, false },
			{ "models/zombie/xenbie_soldier.mdl",  8, 46.0f, false, false },
			{ "models/zombie/zombigaunt.mdl",     10, 42.0f, false, false },
			{ "models/zombie/glowbie.mdl",         8, 38.0f, false, false },
			{ "models/zombie/zombie_hev.mdl",      6, 40.0f, false, false },
			{ "models/gonome.mdl",                10, 58.0f, false, false },
			{ "models/stalker.mdl",               10, 34.0f, false, false },
			// Parasites
			{ "models/headcrabclassic.mdl",        7, 54.0f, false, true  },
			{ "models/headcrabblack.mdl",          6, 48.0f, false, true  },
			{ "models/xencrab.mdl",                6, 56.0f, false, true  },
			// Uncommon: Bad Cop's Clone (npc_clonecop)
			{ "models/clone_cop.mdl",             18, 48.0f, false, false },
			// Rare Easter Eggs: G-Man & giant ERROR model
			{ "models/gman_high.mdl",              6, 36.0f, false, false },
			{ "models/error.mdl",                  6, 44.0f, true,  false },
		};

		int totalWeight = 0;
		bool exists[ARRAYSIZE( kGhostPool )] = {};
		for ( int i = 0; i < ARRAYSIZE( kGhostPool ); ++i )
		{
			if ( filesystem->FileExists( kGhostPool[i].path, "GAME" ) )
			{
				exists[i] = true;
				totalWeight += kGhostPool[i].weight;
			}
		}
		if ( totalWeight <= 0 )
			return nullptr;

		int roll = RandomInt( 1, totalWeight );
		for ( int i = 0; i < ARRAYSIZE( kGhostPool ); ++i )
		{
			if ( !exists[i] )
				continue;
			roll -= kGhostPool[i].weight;
			if ( roll <= 0 )
				return &kGhostPool[i];
		}
		return nullptr;
	}

	void SelectDicyaninSequences( C_BaseAnimating *ghost, int &outWalk, int &outIdle, int &outCreepy )
	{
		outWalk = 0;
		outIdle = 0;
		outCreepy = 0;
		CStudioHdr *hdr = ghost ? ghost->GetModelPtr() : nullptr;
		if ( !hdr )
			return;

		int bestWalk = -1, bestWalkScore = -1;
		int bestIdle = -1, bestIdleScore = -1;
		int bestCreepy = -1, bestCreepyScore = -1;

		const int numSeq = hdr->GetNumSeq();
		for ( int s = 0; s < numSeq; ++s )
		{
			const mstudioseqdesc_t &seq = hdr->pSeqdesc( s );
			const char *name = seq.pszLabel();
			if ( !name || !name[0] )
				continue;
			if ( Q_stristr( name, "ragdoll" ) || Q_stristr( name, "dead" ) || Q_stristr( name, "die" ) ||
				Q_stristr( name, "gib" ) || Q_stristr( name, "pose" ) )
			{
				continue;
			}

			int wScore = -1;
			if ( !Q_stricmp( name, "walk_all" ) || !Q_stricmp( name, "walk" ) || !Q_stricmp( name, "run_all" ) )
				wScore = 100;
			else if ( Q_stristr( name, "shamble" ) || Q_stristr( name, "stalk" ) || Q_stristr( name, "walk_" ) )
				wScore = 85;
			else if ( Q_stristr( name, "walk" ) || Q_stristr( name, "scurry" ) || Q_stristr( name, "crawl" ) )
				wScore = 70;
			else if ( Q_stristr( name, "run" ) || Q_stristr( name, "move" ) )
				wScore = 55;
			if ( wScore > bestWalkScore ) { bestWalkScore = wScore; bestWalk = s; }

			int iScore = -1;
			if ( !Q_stricmp( name, "idle01" ) || !Q_stricmp( name, "idle_subtle" ) || !Q_stricmp( name, "idle" ) )
				iScore = 100;
			else if ( Q_stristr( name, "idle" ) || Q_stristr( name, "slump" ) )
				iScore = 75;
			else if ( Q_stristr( name, "stand" ) || Q_stristr( name, "alert" ) )
				iScore = 50;
			if ( iScore > bestIdleScore ) { bestIdleScore = iScore; bestIdle = s; }

			int cScore = -1;
			if ( Q_stristr( name, "tantrum" ) || Q_stristr( name, "swat" ) || Q_stristr( name, "attack" ) || Q_stristr( name, "melee" ) )
				cScore = 90;
			else if ( Q_stristr( name, "leap" ) || Q_stristr( name, "threat" ) || Q_stristr( name, "roar" ) || Q_stristr( name, "flinch" ) )
				cScore = 75;
			else if ( Q_stristr( name, "tie" ) || Q_stristr( name, "alert" ) )
				cScore = 60;
			if ( cScore > bestCreepyScore ) { bestCreepyScore = cScore; bestCreepy = s; }
		}

		outIdle = ( bestIdle >= 0 ) ? bestIdle : 0;
		outWalk = ( bestWalk >= 0 ) ? bestWalk : outIdle;
		outCreepy = ( bestCreepy >= 0 ) ? bestCreepy : outIdle;
	}

	bool FindScaryDicyaninSpawn( C_BasePlayer *player, const Vector &headPos, const Vector &headFwd,
		DicyaninBehavior_t wantBehavior, bool isSmallParasite,
		Vector &outFloorPos, QAngle &outAngles, Vector &outCornerEscape )
	{
		Vector flatFwd( headFwd.x, headFwd.y, 0.0f );
		if ( VectorNormalize( flatFwd ) < 0.01f )
			flatFwd.Init( 1.0f, 0.0f, 0.0f );
		const float baseYaw = RAD2DEG( atan2f( flatFwd.y, flatFwd.x ) );
		const float chestH = isSmallParasite ? 14.0f : 48.0f;

		bool found = false;
		float bestScore = -1e9f;
		Vector bestFloor = vec3_origin;
		QAngle bestAng = vec3_angle;
		Vector bestEscape = vec3_origin;

		for ( int attempt = 0; attempt < 18; ++attempt )
		{
			const float side = ( RandomInt( 0, 1 ) == 0 ) ? -1.0f : 1.0f;
			float yawOffset = 0.0f;
			if ( wantBehavior == DICYANIN_AMBUSH_BEHIND )
				yawOffset = side * RandomFloat( 95.0f, 172.0f );
			else if ( wantBehavior == DICYANIN_CORNER_PEEK )
				yawOffset = side * RandomFloat( 22.0f, 75.0f );
			else
				yawOffset = side * RandomFloat( 24.0f, 92.0f );

			const float wantDist = ( wantBehavior == DICYANIN_AMBUSH_BEHIND )
				? RandomFloat( 230.0f, 520.0f )
				: RandomFloat( 260.0f, 760.0f );

			Vector probeDir;
			AngleVectors( QAngle( 0.0f, baseYaw + yawOffset, 0.0f ), &probeDir );

			trace_t trFwd;
			UTIL_TraceLine( headPos, headPos + probeDir * wantDist, MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &trFwd );
			const float hitDist = wantDist * trFwd.fraction;
			const float standDist = ( trFwd.fraction < 1.0f ) ? ( hitDist - 42.0f ) : wantDist;
			if ( standDist < 220.0f )
				continue;

			const Vector midAir = headPos + probeDir * standDist;
			trace_t trDown;
			UTIL_TraceLine( midAir + Vector( 0, 0, 48.0f ), midAir - Vector( 0, 0, 260.0f ),
				MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &trDown );
			if ( !trDown.DidHit() || trDown.startsolid || trDown.plane.normal.z < 0.65f )
				continue;

			const Vector floorPos = trDown.endpos;
			const Vector chestPos = floorPos + Vector( 0, 0, chestH );
			if ( enginetrace->GetPointContents( chestPos ) & CONTENTS_SOLID )
				continue;

			// Never pop in directly in the center of the player's gaze!
			Vector dirFromHead = chestPos - headPos;
			const float trueDist = VectorNormalize( dirFromHead );
			const float gazeDot = DotProduct( headFwd, dirFromHead );
			if ( gazeDot > 0.80f )
				continue;

			trace_t trLos;
			UTIL_TraceLine( headPos, chestPos, MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &trLos );
			if ( trLos.fraction < 0.95f )
				continue;

			// Score candidate by actual map scariness:
			// 1) Low light / dark shadow bonus
			float score = 0.0f;
			const Vector lightRGB = engine->GetLightForPointFast( chestPos, true );
			const float lum = 0.299f * lightRGB.x + 0.587f * lightRGB.y + 0.114f * lightRGB.z;
			score += clamp( ( 0.45f - lum ) * 7.0f, -1.5f, 3.2f );

			// 2) Corner / doorway edge detection: one lateral trace blocked, other open = peeking around a corner!
			Vector rightVec( -probeDir.y, probeDir.x, 0.0f );
			trace_t trLeft, trRight;
			UTIL_TraceLine( chestPos, chestPos - rightVec * 36.0f, MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &trLeft );
			UTIL_TraceLine( chestPos, chestPos + rightVec * 36.0f, MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &trRight );
			const bool leftWall = trLeft.DidHit();
			const bool rightWall = trRight.DidHit();
			Vector escapeDir = vec3_origin;
			if ( leftWall != rightWall )
			{
				score += ( wantBehavior == DICYANIN_CORNER_PEEK ) ? 4.5f : 2.8f;
				escapeDir = leftWall ? -rightVec : rightVec;
			}
			else if ( leftWall && rightWall )
			{
				// Narrow creepy corridor!
				score += 2.2f;
			}

			// 3) Sweet-spot distance & out-of-fovea peripheral ambush bonus
			if ( trueDist >= 280.0f && trueDist <= 620.0f )
				score += 1.6f;
			if ( gazeDot < 0.55f )
				score += 1.2f;
			score += RandomFloat( 0.0f, 1.1f );

			if ( score > bestScore )
			{
				bestScore = score;
				bestFloor = floorPos;
				const Vector toPlayer = headPos - floorPos;
				bestAng.Init( 0.0f, RAD2DEG( atan2f( toPlayer.y, toPlayer.x ) ), 0.0f );
				bestEscape = escapeDir;
				found = true;
			}
		}

		if ( found )
		{
			outFloorPos = bestFloor;
			outAngles = bestAng;
			outCornerEscape = bestEscape;
		}
		return found;
	}

	void UpdateDicyaninGhost( C_BasePlayer *player )
	{
		const float now = gpGlobals->realtime;
		const float dt = ( s_dicyanin.lastUpdateTime >= 0.0f ) ? clamp( now - s_dicyanin.lastUpdateTime, 0.0f, 0.1f ) : 0.0f;
		s_dicyanin.lastUpdateTime = now;

		if ( !ez2vr_dicyanin_filter.GetBool() )
		{
			if ( s_dicyanin.active || s_dicyanin.pendingLoad )
				s_dicyanin.DespawnEntity();
			s_dicyanin.nextSpawnTime = 0.0f;
			return;
		}

		// Detect player weapon firing to startle/dismiss any active phantom silhouette
		bool firedNow = false;
		const bool attackDown = ( player->m_nButtons & IN_ATTACK ) != 0;
		if ( attackDown && !s_dicyanin.prevAttackButton )
			firedNow = true;
		s_dicyanin.prevAttackButton = attackDown;
		if ( C_BaseCombatWeapon *wpn = player->GetActiveWeapon() )
		{
			const float nextAtk = wpn->NextPrimaryAttack();
			if ( s_dicyanin.lastWeaponAttack >= 0.0f && nextAtk > s_dicyanin.lastWeaponAttack + 0.01f )
				firedNow = true;
			s_dicyanin.lastWeaponAttack = nextAtk;
		}
		else
		{
			s_dicyanin.lastWeaponAttack = -1.0f;
		}

		const Vector &headPos = g_EZ2VRManager.GetHeadOrigin();
		Vector headFwd;
		g_EZ2VRManager.GetHeadVectors( &headFwd, nullptr, nullptr );

		// Complete pending dynamic model load if one was queued
		if ( s_dicyanin.pendingLoad )
		{
			const int idx = s_dicyanin.modelIndex.Get();
			if ( idx == -1 )
			{
				s_dicyanin.pendingLoad = false;
				s_dicyanin.nextSpawnTime = now + RandomFloat( 6.0f, 13.0f );
				return;
			}
			if ( IsDynamicModelIndex( idx ) && modelinfo->IsDynamicModelLoading( idx ) )
				return;

			MDLCACHE_CRITICAL_SECTION();
			const model_t *mdl = modelinfo->GetModel( idx );
			if ( !mdl || !modelinfo->GetStudiomodel( mdl ) )
			{
				s_dicyanin.pendingLoad = false;
				s_dicyanin.nextSpawnTime = now + RandomFloat( 6.0f, 13.0f );
				return;
			}

			C_BaseAnimating *ghost = new C_BaseAnimating;
			if ( !ghost->InitializeAsClientEntityByIndex( idx, RENDER_GROUP_OTHER ) )
			{
				ghost->Release();
				s_dicyanin.pendingLoad = false;
				s_dicyanin.nextSpawnTime = now + RandomFloat( 6.0f, 13.0f );
				return;
			}
			ghost->AddEffects( EF_NODRAW );
			ghost->DontRecordInTools();
			SelectDicyaninSequences( ghost, s_dicyanin.walkSeq, s_dicyanin.idleSeq, s_dicyanin.creepySeq );
			const int startSeq = ( s_dicyanin.behavior == DICYANIN_CORNER_PEEK ) ? s_dicyanin.idleSeq : s_dicyanin.walkSeq;
			ghost->SetSequence( startSeq );
			s_dicyanin.animCycle = RandomFloat( 0.0f, 1.0f );
			ghost->SetCycle( s_dicyanin.animCycle );
			const Vector renderOrigin = s_dicyanin.isErrorModel
				? ( s_dicyanin.origin + Vector( 0, 0, 26.0f ) )
				: s_dicyanin.origin;
			ghost->SetAbsOrigin( renderOrigin );
			ghost->SetAbsAngles( s_dicyanin.angles );
			ghost->InvalidateBoneCache();
			s_dicyanin.entity = ghost;
			s_dicyanin.pendingLoad = false;
			s_dicyanin.active = true;
			s_dicyanin.spawnTime = now;
			s_dicyanin.lifetime = ( s_dicyanin.behavior == DICYANIN_AMBUSH_BEHIND )
				? RandomFloat( 9.5f, 14.5f )
				: RandomFloat( 6.0f, 10.5f );
			s_dicyanin.stareTime = 0.0f;
			s_dicyanin.hasBeenSeen = false;
			s_dicyanin.spottedFreeze = ( RandomInt( 0, 1 ) == 0 );
			s_dicyanin.vanishStart = -1.0f;
			return;
		}

		if ( s_dicyanin.active )
		{
			C_BaseAnimating *ghost = s_dicyanin.entity.Get();
			if ( !ghost )
			{
				s_dicyanin.DespawnEntity();
				s_dicyanin.nextSpawnTime = now + RandomFloat( 8.0f, 18.0f );
				return;
			}

			const float chestH = s_dicyanin.isSmallParasite ? 14.0f : 48.0f;
			Vector toPlayer = headPos - s_dicyanin.origin;
			const float dist = toPlayer.Length();
			Vector dirToGhost = ( s_dicyanin.origin + Vector( 0, 0, chestH ) ) - headPos;
			const float gazeDot = ( VectorNormalize( dirToGhost ) > 0.01f ) ? DotProduct( headFwd, dirToGhost ) : -1.0f;
			const bool inView = gazeDot > 0.72f;
			const bool directStare = gazeDot > 0.945f;
			if ( inView )
				s_dicyanin.hasBeenSeen = true;

			// Animated movement & creepy behavior logic
			Vector moveDir( toPlayer.x, toPlayer.y, 0.0f );
			const float flatDist = VectorNormalize( moveDir );
			float curSpeed = 0.0f;
			int desiredSeq = s_dicyanin.idleSeq;
			float animRate = 0.85f;

			if ( s_dicyanin.vanishStart < 0.0f )
			{
				if ( s_dicyanin.behavior == DICYANIN_STALK_APPROACH )
				{
					if ( directStare && s_dicyanin.spottedFreeze )
					{
						// Weeping-Angel style eerie freeze / threat posture when caught staring
						curSpeed = 0.0f;
						desiredSeq = s_dicyanin.creepySeq;
						animRate = 1.15f;
					}
					else if ( directStare && !s_dicyanin.spottedFreeze )
					{
						// Sudden terrifying burst lunge toward the player before glitching out!
						curSpeed = s_dicyanin.moveSpeed * 1.55f;
						desiredSeq = s_dicyanin.walkSeq;
						animRate = 1.45f;
					}
					else if ( flatDist > 195.0f )
					{
						curSpeed = s_dicyanin.moveSpeed;
						desiredSeq = s_dicyanin.walkSeq;
						animRate = 1.0f;
					}
				}
				else if ( s_dicyanin.behavior == DICYANIN_CORNER_PEEK )
				{
					if ( directStare && s_dicyanin.cornerEscapeDir.LengthSqr() > 0.1f )
					{
						// Creep back behind the dark corner when spotted!
						moveDir = s_dicyanin.cornerEscapeDir;
						curSpeed = s_dicyanin.moveSpeed * 0.85f;
						desiredSeq = s_dicyanin.walkSeq;
						animRate = 1.1f;
					}
					else
					{
						curSpeed = 0.0f;
						desiredSeq = ( s_dicyanin.stareTime > 0.15f ) ? s_dicyanin.creepySeq : s_dicyanin.idleSeq;
						animRate = 0.90f;
					}
				}
				else // DICYANIN_AMBUSH_BEHIND
				{
					if ( !s_dicyanin.hasBeenSeen && flatDist > 210.0f )
					{
						// Silently creep closer from behind until player turns around!
						curSpeed = s_dicyanin.moveSpeed * 0.95f;
						desiredSeq = s_dicyanin.walkSeq;
						animRate = 1.0f;
					}
					else
					{
						curSpeed = 0.0f;
						desiredSeq = directStare ? s_dicyanin.creepySeq : s_dicyanin.idleSeq;
						animRate = 1.05f;
					}
				}
			}

			// Advance grounded floor locomotion safely without clipping walls or floating off drops
			if ( curSpeed > 1.0f && dt > 0.0f )
			{
				const Vector step = moveDir * ( curSpeed * dt );
				const Vector nextXY = s_dicyanin.origin + step;
				trace_t trStep;
				UTIL_TraceLine( s_dicyanin.origin + Vector( 0, 0, 20.0f ), nextXY + Vector( 0, 0, 20.0f ),
					MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &trStep );
				if ( !trStep.DidHit() )
				{
					trace_t trFloor;
					UTIL_TraceLine( nextXY + Vector( 0, 0, 26.0f ), nextXY - Vector( 0, 0, 48.0f ),
						MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &trFloor );
					if ( trFloor.DidHit() && !trFloor.startsolid && trFloor.plane.normal.z >= 0.65f )
						s_dicyanin.origin = trFloor.endpos;
				}
			}

			if ( s_dicyanin.isErrorModel )
			{
				// Giant ERROR model ominously hovers and slowly rotates toward the player
				const float hoverZ = 26.0f + 3.5f * sinf( now * 2.4f );
				s_dicyanin.angles.Init( 0.0f, AngleNormalize( s_dicyanin.angles.y + dt * 52.0f ), 0.0f );
				ghost->SetAbsOrigin( s_dicyanin.origin + Vector( 0, 0, hoverZ ) );
				ghost->SetAbsAngles( s_dicyanin.angles );
			}
			else
			{
				if ( ghost->GetSequence() != desiredSeq )
				{
					ghost->SetSequence( desiredSeq );
					s_dicyanin.animCycle = 0.0f;
				}
				const float seqRate = MAX( 0.35f, ghost->GetSequenceCycleRate( ghost->GetModelPtr(), desiredSeq ) );
				s_dicyanin.animCycle = fmodf( s_dicyanin.animCycle + dt * seqRate * animRate, 1.0f );
				ghost->SetCycle( s_dicyanin.animCycle );

				const float targetYaw = RAD2DEG( atan2f( toPlayer.y, toPlayer.x ) );
				const float jitterYaw = ( s_dicyanin.vanishStart >= 0.0f ) ? ( sinf( now * 85.0f ) * 12.0f ) : 0.0f;
				s_dicyanin.angles.Init( 0.0f, targetYaw + jitterYaw, 0.0f );
				ghost->SetAbsOrigin( s_dicyanin.origin );
				ghost->SetAbsAngles( s_dicyanin.angles );
			}
			ghost->InvalidateBoneCache();

			// Check vanish conditions: direct stare > 0.68s, approached < 175u, weapon fired, or expired
			if ( s_dicyanin.vanishStart < 0.0f )
			{
				if ( directStare )
					s_dicyanin.stareTime += dt;
				else
					s_dicyanin.stareTime = MAX( 0.0f, s_dicyanin.stareTime - dt * 0.5f );

				const bool expired = ( now - s_dicyanin.spawnTime ) >= s_dicyanin.lifetime;
				const bool tooClose = dist < 175.0f;
				const bool spotted = s_dicyanin.stareTime >= 0.68f;
				if ( expired || tooClose || spotted || firedNow )
					s_dicyanin.vanishStart = now;
			}
			else if ( ( now - s_dicyanin.vanishStart ) >= 0.26f )
			{
				s_dicyanin.DespawnEntity();
				s_dicyanin.nextSpawnTime = now + RandomFloat( 8.0f, 18.5f );
			}
			return;
		}

		// No ghost active yet: wait for random cooldown then spawn a scary map-aware apparition
		if ( s_dicyanin.nextSpawnTime <= 0.0f )
		{
			s_dicyanin.nextSpawnTime = now + RandomFloat( 3.5f, 7.5f );
			return;
		}
		if ( now < s_dicyanin.nextSpawnTime )
			return;

		const DicyaninModelEntry *chosen = PickRandomDicyaninModel();
		if ( !chosen )
		{
			s_dicyanin.nextSpawnTime = now + 15.0f;
			return;
		}

		const int bRoll = RandomInt( 1, 100 );
		const DicyaninBehavior_t wantBehavior = ( bRoll <= 50 ) ? DICYANIN_STALK_APPROACH
			: ( bRoll <= 80 ? DICYANIN_CORNER_PEEK : DICYANIN_AMBUSH_BEHIND );

		Vector floorPos, escapeDir;
		QAngle faceAng;
		if ( !FindScaryDicyaninSpawn( player, headPos, headFwd, wantBehavior, chosen->isSmallParasite,
			floorPos, faceAng, escapeDir ) )
		{
			s_dicyanin.nextSpawnTime = now + RandomFloat( 2.0f, 4.0f );
			return;
		}

		s_dicyanin.origin = floorPos;
		s_dicyanin.angles = faceAng;
		s_dicyanin.cornerEscapeDir = escapeDir;
		s_dicyanin.behavior = wantBehavior;
		s_dicyanin.moveSpeed = chosen->moveSpeed;
		s_dicyanin.isErrorModel = chosen->isErrorModel;
		s_dicyanin.isSmallParasite = chosen->isSmallParasite;
		if ( Q_stricmp( s_dicyanin.modelPath.Get(), chosen->path ) != 0 || s_dicyanin.modelIndex.Get() == -1 )
		{
			s_dicyanin.modelPath = chosen->path;
			int idx = modelinfo->GetModelIndex( chosen->path );
			if ( idx == -1 )
				idx = modelinfo->RegisterDynamicModel( chosen->path, true );
			s_dicyanin.modelIndex.Set( idx );
		}
		s_dicyanin.pendingLoad = true;
	}

	void DrawDicyaninGhost()
	{
		if ( !s_dicyanin.active || !ez2vr_dicyanin_filter.GetBool() )
			return;
		C_BaseAnimating *ghost = s_dicyanin.entity.Get();
		if ( !ghost )
			return;
		EnsureNVGMaterials();
		if ( !s_dicyaninMat.IsValid() )
			return;

		const float now = gpGlobals->realtime;
		float alpha = clamp( ( now - s_dicyanin.spawnTime ) / 0.45f, 0.0f, 1.0f ) * 0.86f;
		// Subtle CRT static flicker
		alpha *= 0.90f + 0.10f * sinf( now * 31.0f ) * cosf( now * 17.0f );
		if ( s_dicyanin.vanishStart >= 0.0f )
		{
			const float v = clamp( ( now - s_dicyanin.vanishStart ) / 0.24f, 0.0f, 1.0f );
			const float strobe = ( sinf( now * 95.0f ) > -0.15f ) ? 1.0f : 0.15f;
			alpha *= ( 1.0f - v ) * strobe;
		}
		if ( alpha <= 0.02f )
			return;

		MDLCACHE_CRITICAL_SECTION();
		C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );
		float savedColor[3] = { 1.0f, 1.0f, 1.0f };
		render->GetColorModulation( savedColor );
		const float savedBlend = render->GetBlend();

		const float ghostTint[3] = { s_dicyanin.isErrorModel ? 1.0f : 0.85f,
			s_dicyanin.isErrorModel ? 0.12f : 0.18f,
			s_dicyanin.isErrorModel ? 0.58f : 0.35f };
		render->SetColorModulation( ghostTint );
		render->SetBlend( alpha );
		modelrender->ForcedMaterialOverride( static_cast<IMaterial *>( s_dicyaninMat ) );
		ghost->DrawModel( STUDIO_RENDER );
		modelrender->ForcedMaterialOverride( nullptr );

		render->SetBlend( savedBlend );
		render->SetColorModulation( savedColor );
	}

	void DrawSquadCommandLaser()
	{
		if ( !s_squadActive || !s_squadRayOrigin.IsValid() || !s_squadRayDir.IsValid() )
			return;

		const Vector endPos = s_squadHitValid ? s_squadHitPos : ( s_squadRayOrigin + s_squadRayDir * 320.0f );
		const bool isRecall = ( s_squadTarget == SQUAD_RECALL );
		const bool isNpc = ( s_squadTarget == SQUAD_TARGET_NPC );
		const Color beamOuter = isRecall ? Color( 255, 138, 48, 255 )
			: ( isNpc ? Color( 255, 92, 42, 255 ) : Color( 255, 36, 30, 255 ) );
		const Color beamCore( 255, 226, 214, 255 );

		RenderLine( s_squadRayOrigin, endPos, beamOuter, true );
		// Subtle offset core stroke for vivid visibility in stereo VR
		Vector perp = CrossProduct( s_squadRayDir, Vector( 0, 0, 1 ) );
		if ( VectorNormalize( perp ) < 0.01f )
			perp.Init( 1, 0, 0 );
		RenderLine( s_squadRayOrigin + perp * 0.12f, endPos + perp * 0.12f, beamCore, true );

		if ( !s_squadHitValid )
			return;

		Vector normal = s_squadHitNormal;
		if ( !normal.IsValid() || VectorNormalize( normal ) < 0.01f )
			normal.Init( 0, 0, 1 );
		Vector t1 = CrossProduct( normal, fabsf( normal.z ) < 0.9f ? Vector( 0, 0, 1 ) : Vector( 1, 0, 0 ) );
		VectorNormalize( t1 );
		const Vector t2 = CrossProduct( normal, t1 );
		const Vector ringCenter = endPos + normal * 0.85f;

		const float pulse = 1.0f + 0.12f * sinf( gpGlobals->curtime * 10.0f );
		const float radius = ( isRecall ? 12.0f : ( isNpc ? 14.0f : 16.0f ) ) * pulse;
		constexpr int kSegs = 20;
		const float step = ( 2.0f * M_PI_F ) / static_cast<float>( kSegs );
		for ( int i = 0; i < kSegs; ++i )
		{
			const float a0 = step * static_cast<float>( i );
			const float a1 = step * static_cast<float>( i + 1 );
			const Vector p0 = ringCenter + ( t1 * cosf( a0 ) + t2 * sinf( a0 ) ) * radius;
			const Vector p1 = ringCenter + ( t1 * cosf( a1 ) + t2 * sinf( a1 ) ) * radius;
			RenderLine( p0, p1, beamOuter, true );
			const Vector q0 = ringCenter + ( t1 * cosf( a0 ) + t2 * sinf( a0 ) ) * ( radius * 0.72f );
			const Vector q1 = ringCenter + ( t1 * cosf( a1 ) + t2 * sinf( a1 ) ) * ( radius * 0.72f );
			RenderLine( q0, q1, beamCore, true );
		}
		// Tactical Combine waypoint vertical pin + ground cross ticks
		RenderLine( ringCenter, ringCenter + normal * ( isRecall ? 10.0f : 18.0f ), beamCore, true );
		RenderLine( ringCenter - t1 * ( radius * 1.25f ), ringCenter - t1 * ( radius * 0.45f ), beamOuter, true );
		RenderLine( ringCenter + t1 * ( radius * 0.45f ), ringCenter + t1 * ( radius * 1.25f ), beamOuter, true );
		RenderLine( ringCenter - t2 * ( radius * 1.25f ), ringCenter - t2 * ( radius * 0.45f ), beamOuter, true );
		RenderLine( ringCenter + t2 * ( radius * 0.45f ), ringCenter + t2 * ( radius * 1.25f ), beamOuter, true );
	}
	CUtlVector<CHandle<C_BaseCombatWeapon>> s_weapons;
	Vector s_wheelCenter, s_wheelRight, s_wheelNormal;
	int s_selected = -1;
	bool s_hasWheelPointer = false;
	float s_pointerX = 0.0f, s_pointerY = 0.0f;

	// Flat-top hexagonal honeycomb axial coordinates (q, r) radiating around center (0, 0):
	// Ring 1 = 6 adjacent hexes, Ring 2 = 12 outer honeycomb hexes (supports up to 18 weapons cleanly).
	struct HexAxial { int q; int r; };
	constexpr HexAxial kHoneycombSlots[18] =
	{
		// Inner ring (6 hexes directly hugging center readout hex)
		{  0, -1 }, {  1, -1 }, {  1,  0 }, {  0,  1 }, { -1,  1 }, { -1,  0 },
		// Outer ring (12 hexes tiling cleanly around Ring 1)
		{  0, -2 }, {  1, -2 }, {  2, -2 }, {  2, -1 }, {  2,  0 }, {  1,  1 },
		{  0,  2 }, { -1,  2 }, { -2,  2 }, { -2,  1 }, { -2,  0 }, { -1, -1 },
	};

	Vector2D WheelIconCenter( int index, int count )
	{
		if ( index >= 0 && index < 18 )
		{
			const float q = static_cast<float>( kHoneycombSlots[index].q );
			const float r = static_cast<float>( kHoneycombSlots[index].r );
			const float step = kHexRadius * kHexSpacing;
			const float cx = kWheelCenterPixel + q * 1.5f * step;
			const float cy = kWheelCenterPixel + ( r + q * 0.5f ) * kSqrt3 * step;
			return Vector2D( cx, cy );
		}
		// Graceful fallback ring if somehow > 18 weapons exist
		const int extra = index - 18;
		const int extraCount = MAX( 1, count - 18 );
		const float angle = ( 2.0f * M_PI_F * extra ) / static_cast<float>( extraCount );
		return Vector2D( kWheelCenterPixel + sinf( angle ) * 212.0f, kWheelCenterPixel - cosf( angle ) * 212.0f );
	}

	int PickWheelIcon( const Vector2D &pointer, int previous )
	{
		int nearest = -1;
		float best = Square( kWheelCapture );
		for ( int i = 0; i < s_weapons.Count(); ++i )
		{
			if ( !s_weapons[i].Get() )
				continue;
			const float distance = ( pointer - WheelIconCenter( i, s_weapons.Count() ) ).LengthSqr();
			if ( distance < best )
			{
				best = distance;
				nearest = i;
			}
		}
		const Vector2D centerPt( static_cast<float>( kWheelCenterPixel ), static_cast<float>( kWheelCenterPixel ) );
		const float centerDist = ( pointer - centerPt ).LengthSqr();
		if ( centerDist < Square( kWheelCenterCapture ) && ( nearest < 0 || centerDist < best ) )
		{
			best = centerDist;
			nearest = kWheelEmptyHands;
		}
		if ( previous == kWheelEmptyHands )
		{
			if ( centerDist <= Square( kWheelCenterRetention ) &&
				( nearest < 0 || sqrtf( centerDist ) <= sqrtf( best ) + 7.0f ) )
				return kWheelEmptyHands;
		}
		else if ( s_weapons.IsValidIndex( previous ) && s_weapons[previous].Get() )
		{
			const float previousDistance = ( pointer - WheelIconCenter( previous, s_weapons.Count() ) ).LengthSqr();
			if ( previousDistance <= Square( kWheelRetention ) &&
				( nearest < 0 || sqrtf( previousDistance ) <= sqrtf( best ) + 7.0f ) )
				return previous;
		}
		return nearest;
	}

	class CWeaponWheelPanel : public vgui::Panel
	{
	public:
		CWeaponWheelPanel() : BaseClass( nullptr, "EZ2VRWheel" )
		{
			SetSize( kWheelSize, kWheelSize );
			SetPaintBackgroundEnabled( false );
			SetPaintBorderEnabled( false );
			SetMouseInputEnabled( false );
		}

		void Paint() override
		{
			const int count = s_weapons.Count();
			if ( count == 0 )
				return;
			vgui::ISurface *surface = vgui::surface();
			if ( !surface )
				return;
			s_holo.Ensure();

			C_BasePlayer *player = C_BasePlayer::GetLocalPlayer();
			C_BaseCombatWeapon *activeWeapon = player ? player->GetActiveWeapon() : nullptr;

			// Draw hexagonal honeycomb weapon slots (matching reference image 1 in Combine Red!)
			for ( int i = 0; i < count; ++i )
			{
				C_BaseCombatWeapon *weapon = s_weapons[i].Get();
				if ( !weapon )
					continue;
				const Vector2D center = WheelIconCenter( i, count );
				const bool hovered = ( i == s_selected );
				const bool equipped = ( weapon == activeWeapon );

				const float outerR = hovered ? ( kHexRadius + 2.5f ) : kHexRadius;
				const float innerR = outerR - ( hovered ? 5.2f : 4.2f );

				// 1. Soft outer crimson neon bloom halo
				DrawHexRing( surface, center.x, center.y, outerR + 5.5f, outerR,
					hovered ? Color( 255, 58, 48, 120 ) : kRedHalo );
				// 2. Translucent dark smoked crimson glass interior
				DrawFilledHex( surface, center.x, center.y, innerR,
					hovered ? kHexGlassHot : kHexGlassIdle );
				// 3. Crisp glowing double-layer hexagonal frame border
				DrawHexRing( surface, center.x, center.y, outerR, innerR,
					hovered ? kRedBright : ( equipped ? Color( 255, 112, 92, 255 ) : kRedPrimary ) );
				// 4. Subtle inner holographic rim hairline
				DrawHexRing( surface, center.x, center.y, innerR - 2.0f, innerR - 3.4f,
					hovered ? Color( 255, 120, 108, 165 ) : Color( 255, 48, 42, 72 ) );

				// 5. Crisp glowing white weapon silhouette with subtle red holographic glow behind it
				const CHudTexture *iconCore = weapon->GetSpriteInactive();
				const CHudTexture *iconGlow = weapon->GetSpriteActive();
				const CHudTexture *icon = iconCore ? iconCore : iconGlow;
				if ( icon && icon->Width() > 0 && icon->Height() > 0 )
				{
					const float maxW = hovered ? 64.0f : 58.0f;
					const float maxH = hovered ? 40.0f : 36.0f;
					const float scale = MIN( maxW / icon->Width(), maxH / icon->Height() );
					const int w = MAX( 1, static_cast<int>( icon->Width() * scale ) );
					const int h = MAX( 1, static_cast<int>( icon->Height() * scale ) );
					const int ix = static_cast<int>( center.x ) - w / 2;
					const int iy = static_cast<int>( center.y ) - h / 2 - 4;
					if ( iconGlow )
						iconGlow->DrawSelf( ix, iy, w, h, hovered ? Color( 255, 62, 52, 220 ) : Color( 255, 36, 30, 145 ) );
					icon->DrawSelf( ix, iy, w, h, hovered ? Color( 255, 252, 248, 255 ) : Color( 255, 232, 226, 240 ) );
				}
				else
				{
					wchar_t slotNum[12];
					V_swprintf_safe( slotNum, L"%d", i + 1 );
					DrawGlowText( surface, GetScheme(), static_cast<int>( center.x ), static_cast<int>( center.y ) - 4,
						slotNum, s_holo.fontSub, s_holo.fontSubGlow, kRedBright, kRedGlow, ALIGN_CENTER, true );
				}

				// 6. Compact bottom ammo badge inside hex
				if ( player )
				{
					const AmmoStatus st = ReadAmmo( *player, *weapon );
					wchar_t badge[20] = {};
					if ( st.energy && st.capacity > 0 )
						V_swprintf_safe( badge, L"%d%%", clamp( static_cast<int>( 100.0f * st.clip / st.capacity + 0.5f ), 0, 100 ) );
					else if ( st.clip >= 0 )
						V_swprintf_safe( badge, L"%d", st.clip );
					else if ( st.reserve >= 0 )
						V_swprintf_safe( badge, L"%d", st.reserve );
					if ( badge[0] )
					{
						DrawGlowText( surface, GetScheme(), static_cast<int>( center.x ),
							static_cast<int>( center.y ) + 23, badge, s_holo.fontSmall, s_holo.fontSmallGlow,
							hovered ? kRedBright : kRedSub, kRedGlow, ALIGN_CENTER, true );
					}
				}
			}

			// Center honeycomb hexagon:
			// - Hovering an outer weapon hex shows that weapon's name + live ammo.
			// - Hovering the center hex (or idle) acts as the "EMPTY HANDS" holster slot!
			const bool emptyHovered = ( s_selected == kWheelEmptyHands );
			const bool isUnarmed = ( activeWeapon == nullptr );
			C_BaseCombatWeapon *focusWeapon = s_weapons.IsValidIndex( s_selected ) ? s_weapons[s_selected].Get() : nullptr;

			const float centerR = emptyHovered ? ( kHexRadius + 2.5f ) : ( kHexRadius - 1.0f );
			const float centerInner = centerR - ( emptyHovered ? 5.2f : 3.8f );
			DrawHexRing( surface, kWheelCenterPixel, kWheelCenterPixel, centerR + 5.0f, centerR,
				emptyHovered ? Color( 255, 58, 48, 125 ) : kRedHalo );
			DrawFilledHex( surface, kWheelCenterPixel, kWheelCenterPixel, centerInner,
				emptyHovered ? kHexGlassHot : kHexGlassCenter );
			DrawHexRing( surface, kWheelCenterPixel, kWheelCenterPixel, centerR, centerInner,
				emptyHovered ? kRedBright : ( isUnarmed ? Color( 255, 112, 92, 255 ) : kRedPrimary ) );
			DrawHexRing( surface, kWheelCenterPixel, kWheelCenterPixel, centerInner - 2.0f, centerInner - 3.4f,
				emptyHovered ? Color( 255, 120, 108, 165 ) : Color( 255, 48, 42, 72 ) );

			if ( focusWeapon && player )
			{
				const char *printName = focusWeapon->GetPrintName();
				wchar_t fallback[80];
				const wchar_t *label = g_pVGuiLocalize->Find( printName );
				if ( !label )
				{
					g_pVGuiLocalize->ConvertANSIToUnicode( printName, fallback, sizeof( fallback ) );
					label = fallback;
				}
				vgui::HFont labelFont = s_holo.fontSmall != vgui::INVALID_FONT
					? s_holo.fontSmall : vgui::scheme()->GetIScheme( GetScheme() )->GetFont( "Default" );
				int lw = 0, lh = 0;
				surface->GetTextSize( labelFont, label, lw, lh );
				const wchar_t *space = lw > 78 ? wcschr( label, L' ' ) : nullptr;
				if ( space && space > label && space[1] )
				{
					wchar_t line1[40] = {};
					const int n1 = MIN( static_cast<int>( space - label ), 39 );
					wcsncpy( line1, label, n1 );
					line1[n1] = L'\0';
					DrawGlowText( surface, GetScheme(), kWheelCenterPixel, kWheelCenterPixel - 18, line1,
						s_holo.fontSmall, s_holo.fontSmallGlow, kRedBright, kRedGlow, ALIGN_CENTER, true );
					DrawGlowText( surface, GetScheme(), kWheelCenterPixel, kWheelCenterPixel - 2, space + 1,
						s_holo.fontSmall, s_holo.fontSmallGlow, kRedBright, kRedGlow, ALIGN_CENTER, true );
				}
				else
				{
					DrawGlowText( surface, GetScheme(), kWheelCenterPixel, kWheelCenterPixel - 11, label,
						s_holo.fontSmall, s_holo.fontSmallGlow, kRedBright, kRedGlow, ALIGN_CENTER, true );
				}

				const AmmoStatus ammo = ReadAmmo( *player, *focusWeapon );
				wchar_t ammoText[32] = {};
				if ( ammo.energy && ammo.capacity > 0 )
					V_swprintf_safe( ammoText, L"%d / %d", ammo.clip, ammo.capacity );
				else if ( ammo.clip >= 0 && ammo.reserve >= 0 )
					V_swprintf_safe( ammoText, L"%d / %d", ammo.clip, ammo.reserve );
				else if ( ammo.clip >= 0 || ammo.reserve >= 0 )
					V_swprintf_safe( ammoText, L"%d", MAX( ammo.clip, ammo.reserve ) );
				if ( ammoText[0] )
				{
					DrawGlowText( surface, GetScheme(), kWheelCenterPixel, kWheelCenterPixel + 15, ammoText,
						s_holo.fontSmall, s_holo.fontSmallGlow, kRedSub, kRedGlow, ALIGN_CENTER, true );
				}
			}
			else
			{
				const Color handCore = emptyHovered ? Color( 255, 250, 246, 255 ) : Color( 255, 224, 214, 225 );
				const Color handGlow = emptyHovered ? Color( 255, 68, 56, 210 ) : kRedGlow;
				DrawEmptyHandGlyph( surface, kWheelCenterPixel, kWheelCenterPixel - 6, handCore, handGlow );
				DrawGlowText( surface, GetScheme(), kWheelCenterPixel, kWheelCenterPixel + 21,
					L"HANDS", s_holo.fontSmall, s_holo.fontSmallGlow,
					emptyHovered ? kRedBright : kRedSub, handGlow, ALIGN_CENTER, true );
			}

			// Draw glowing Combine Red laser cursor ONCE on top of all hexagons
			if ( s_hasWheelPointer )
			{
				DrawFilledHex( surface, s_pointerX, s_pointerY, 8.5f, Color( 255, 42, 34, 150 ) );
				DrawFilledHex( surface, s_pointerX, s_pointerY, 4.5f, Color( 255, 245, 240, 255 ) );
			}
		}

	private:
		DECLARE_CLASS_SIMPLE( CWeaponWheelPanel, vgui::Panel );
	};

	CWeaponWheelPanel *s_wheel = nullptr;

	C_BaseHLPlayer *HudPlayer()
	{
		if ( !ez2vr_spatial_hud.GetBool() || !g_EZ2VRManager.IsEnabled() ||
			g_EZ2VRManager.WantsSoftwareCursor() || engine->IsLevelMainMenuBackground() )
			return nullptr;
		C_BaseHLPlayer *player = dynamic_cast<C_BaseHLPlayer *>( C_BasePlayer::GetLocalPlayer() );
		return player && player->IsAlive() && player->InFirstPersonView() && !player->GetVehicle() &&
			render->GetViewEntity() == player->entindex() ? player : nullptr;
	}

	Vector WristAnchor( const matrix3x4_t &hand )
	{
		Vector anchor, up, forward;
		MatrixGetColumn( hand, 3, anchor );
		MatrixGetColumn( hand, 2, up );
		MatrixGetColumn( hand, 0, forward );
		// Positioned cleanly above the floating off-hand glove wrist cuff
		return anchor + up * 2.5f - forward * 2.5f;
	}

	bool CanPlace( const Vector &anchor )
	{
		const Vector &head = g_EZ2VRManager.GetHeadOrigin();
		return anchor.IsValid() && head.IsValid() && anchor.DistToSqr( head ) >= Square( 6.0f );
	}

	bool GetAmmoAnchor( const C_BaseCombatWeapon *weapon, Vector &anchor )
	{
		if ( !EZ2VR_ReplacesWeaponViewModel( weapon ) )
			return false;
		const matrix3x4_t *hand = g_EZ2VRManager.GetHandWorld( EZ2VR_WeaponHand() );
		if ( !hand )
			return false;
		if ( EZ2VR_GetWeaponHudAnchor( anchor ) && CanPlace( anchor ) )
			return true;
		anchor = WristAnchor( *hand );
		return CanPlace( anchor );
	}

	void DrawPanel( CSpatialHudPanel &panel, const Vector &center, float worldWidth )
	{
		Vector normal = g_EZ2VRManager.GetHeadOrigin() - center;
		VectorNormalize( normal );
		Vector right = CrossProduct( Vector( 0, 0, 1 ), normal );
		if ( VectorNormalize( right ) < 0.01f )
		{
			right = CrossProduct( Vector( 0, 1, 0 ), normal );
			VectorNormalize( right );
		}
		const Vector up = CrossProduct( normal, right );
		const float height = worldWidth * panel.GetTall() / panel.GetWide();
		VMatrix panelToWorld;
		panelToWorld.Identity();
		panelToWorld.SetBasisVectors( right, up, normal );
		panelToWorld.SetTranslation( center - right * ( worldWidth * 0.5f ) + up * ( height * 0.5f ) );
		g_pMatSystemSurface->DrawPanelIn3DSpace( panel.GetVPanel(), panelToWorld,
			panel.GetWide(), panel.GetTall(), worldWidth, height );
	}
}

void EZ2VR_CancelWeaponWheel()
{
	s_weapons.RemoveAll();
	s_selected = -1;
	s_hasWheelPointer = false;
}

bool EZ2VR_UpdateWeaponWheel( CUserCmd &cmd, bool down, bool pressed )
{
	C_BaseHLPlayer *player = HudPlayer();
	if ( !ez2vr_weapon_wheel.GetBool() || !player || !g_pMatSystemSurface ||
		gHUD.IsHidden( HIDEHUD_WEAPONSELECTION | HIDEHUD_HEALTH | HIDEHUD_PLAYERDEAD | HIDEHUD_NEEDSUIT ) )
	{
		EZ2VR_CancelWeaponWheel();
		return false;
	}

	const matrix3x4_t *hand = g_EZ2VRManager.GetHandWorld( EZ2VR_WeaponHand() );
	if ( !hand )
	{
		EZ2VR_CancelWeaponWheel();
		return false;
	}
	if ( pressed )
	{
		EZ2VR_CancelWeaponWheel();
		for ( int i = 0; i < player->WeaponCount(); ++i )
		{
			C_BaseCombatWeapon *weapon = player->GetWeapon( i );
			if ( weapon && weapon->CanBeSelected() && player->Weapon_CanSwitchTo( weapon ) )
				s_weapons.AddToTail( weapon );
		}
		AngleVectors( QAngle( 0, g_EZ2VRManager.GetHeadYaw(), 0 ), &s_wheelNormal, &s_wheelRight, nullptr );
		s_wheelCenter = g_EZ2VRManager.GetHeadOrigin() + s_wheelNormal * 30.0f - Vector( 0, 0, 3.0f );
	}
	if ( s_weapons.IsEmpty() )
		return false;

	cmd.buttons &= ~( IN_ATTACK | IN_ATTACK2 );
	Vector origin, forward;
	MatrixGetColumn( *hand, 3, origin );
	MatrixGetColumn( *hand, 0, forward );
	const int previous = s_selected;
	s_selected = -1;
	s_hasWheelPointer = false;
	const float denominator = DotProduct( forward, s_wheelNormal );
	if ( denominator > 0.01f )
	{
		const float distance = DotProduct( s_wheelCenter - origin, s_wheelNormal ) / denominator;
		if ( distance > 0.0f )
		{
			const Vector hit = origin + forward * distance - s_wheelCenter;
			constexpr float pixelsPerInch = kWheelSize / kWheelWidth;
			s_pointerX = kWheelCenterPixel + DotProduct( hit, s_wheelRight ) * pixelsPerInch;
			s_pointerY = kWheelCenterPixel - hit.z * pixelsPerInch;
			s_hasWheelPointer = s_pointerX >= 0.0f && s_pointerX < kWheelSize &&
				s_pointerY >= 0.0f && s_pointerY < kWheelSize;
			if ( s_hasWheelPointer )
				s_selected = PickWheelIcon( Vector2D( s_pointerX, s_pointerY ), previous );
		}
	}
	if ( !down )
	{
		if ( s_selected == kWheelEmptyHands )
		{
			if ( player->GetActiveWeapon() != nullptr )
			{
				engine->ServerCmd( "ez2vr_holster" );
				g_EZ2VRManager.TriggerHaptic( EZ2VR_WeaponHand(), 0.045f, 125.0f, 0.50f );
			}
		}
		else
		{
			C_BaseCombatWeapon *weapon = s_weapons.IsValidIndex( s_selected ) ? s_weapons[s_selected].Get() : nullptr;
			if ( weapon && weapon->GetOwner() == player && weapon->CanBeSelected() && player->Weapon_CanSwitchTo( weapon ) )
			{
				cmd.weaponselect = weapon->entindex();
				cmd.weaponsubtype = weapon->GetSubType();
			}
		}
		EZ2VR_CancelWeaponWheel();
	}
	return true;
}

void EZ2VR_CancelSquadCommand()
{
	s_xHeld = false;
	s_squadActive = false;
	s_squadRecallFired = false;
	s_prevRecallTrigger = false;
	s_squadHitValid = false;
	s_squadTarget = SQUAD_NONE;
	s_prevSquadTarget = SQUAD_NONE;
}

bool EZ2VR_GetSquadGesture( int &hand, EZ2VR_SquadGesture_t &gesture, float &elapsed )
{
	const float now = gpGlobals->realtime;
	if ( s_squadActive )
	{
		hand = 1 - EZ2VR_WeaponHand();
		gesture = ( s_squadRecallFired || s_squadTarget == SQUAD_RECALL )
			? EZ2VR_GESTURE_RECALL_WAVE : EZ2VR_GESTURE_POINT;
		elapsed = MAX( 0.0f, now - s_squadGestureStart );
		return true;
	}
	if ( s_squadPulseGesture != EZ2VR_GESTURE_NONE )
	{
		const float dt = now - s_squadPulseStart;
		if ( dt >= 0.0f && dt < s_squadPulseDuration )
		{
			hand = s_squadPulseHand;
			gesture = s_squadPulseGesture;
			elapsed = dt;
			return true;
		}
		s_squadPulseGesture = EZ2VR_GESTURE_NONE;
	}
	hand = -1;
	gesture = EZ2VR_GESTURE_NONE;
	elapsed = 0.0f;
	return false;
}

bool EZ2VR_UpdateSquadCommand( bool buttonDown, bool buttonPressed, bool recallTriggerDown )
{
	C_BaseHLPlayer *player = HudPlayer();
	if ( !player || gHUD.IsHidden( HIDEHUD_HEALTH | HIDEHUD_PLAYERDEAD | HIDEHUD_NEEDSUIT ) )
	{
		EZ2VR_CancelSquadCommand();
		return false;
	}

	const int pointHand = 1 - EZ2VR_WeaponHand();
	if ( buttonPressed )
	{
		s_xHeld = true;
		s_xPressTime = gpGlobals->realtime;
		s_squadActive = false;
		s_squadRecallFired = false;
		s_prevRecallTrigger = recallTriggerDown;
	}

	if ( s_xHeld && buttonDown )
	{
		const float heldSec = gpGlobals->realtime - s_xPressTime;
		if ( heldSec >= ez2vr_squad_hold_time.GetFloat() )
		{
			if ( !s_squadActive )
			{
				s_squadActive = true;
				s_squadGestureStart = gpGlobals->realtime;
				s_prevSquadTarget = SQUAD_NONE;
				g_EZ2VRManager.TriggerHaptic( pointHand, 0.035f, 140.0f, 0.45f );
			}

			const matrix3x4_t *handPose = g_EZ2VRManager.GetHandWorld( pointHand );
			if ( !handPose )
				handPose = g_EZ2VRManager.GetHandWorld( EZ2VR_WeaponHand() );
			if ( handPose )
			{
				MatrixGetColumn( *handPose, 3, s_squadRayOrigin );
				MatrixGetColumn( *handPose, 0, s_squadRayDir );
				if ( s_squadRayOrigin.IsValid() && VectorNormalize( s_squadRayDir ) > 0.01f )
				{
					trace_t tr;
					UTIL_TraceLine( s_squadRayOrigin, s_squadRayOrigin + s_squadRayDir * 2048.0f,
						MASK_SHOT, player, COLLISION_GROUP_NONE, &tr );
					s_squadHitValid = ( tr.fraction < 1.0f ) && !( tr.surface.flags & SURF_SKY );
					s_squadHitPos = tr.endpos;
					s_squadHitNormal = tr.plane.normal;

					if ( s_squadRayDir.z < -0.72f ||
						( s_squadHitValid && tr.endpos.DistToSqr( player->GetAbsOrigin() ) <= Square( 64.0f ) ) )
					{
						s_squadTarget = SQUAD_RECALL;
					}
					else if ( s_squadHitValid && tr.m_pEnt && tr.m_pEnt->IsNPC() )
					{
						s_squadTarget = SQUAD_TARGET_NPC;
					}
					else if ( s_squadHitValid )
					{
						s_squadTarget = SQUAD_SEND;
					}
					else
					{
						s_squadTarget = SQUAD_NONE;
					}
				}
			}

			if ( recallTriggerDown && !s_prevRecallTrigger && !s_squadRecallFired )
			{
				engine->ServerCmd( "ez2vr_squad_recall" );
				g_EZ2VRManager.TriggerHaptic( pointHand, 0.07f, 155.0f, 0.70f );
				s_squadRecallFired = true;
				s_squadTarget = SQUAD_RECALL;
				s_squadGestureStart = gpGlobals->realtime;
				s_squadPulseGesture = EZ2VR_GESTURE_RECALL_WAVE;
				s_squadPulseStart = gpGlobals->realtime;
				s_squadPulseDuration = 0.72f;
				s_squadPulseHand = pointHand;
			}
			const bool wasRecall = ( s_prevSquadTarget == SQUAD_RECALL );
			const bool nowRecall = ( s_squadTarget == SQUAD_RECALL || s_squadRecallFired );
			if ( wasRecall != nowRecall )
				s_squadGestureStart = gpGlobals->realtime;
			s_prevSquadTarget = s_squadTarget;
		}
		s_prevRecallTrigger = recallTriggerDown;
		return s_squadActive;
	}

	if ( s_xHeld && !buttonDown )
	{
		if ( !s_squadActive )
		{
			// Quick tap on Left X toggles Combine Red NVG!
			engine->ClientCmd_Unrestricted( "impulse 100" );
		}
		else if ( !s_squadRecallFired )
		{
			if ( s_squadTarget == SQUAD_RECALL )
			{
				engine->ServerCmd( "ez2vr_squad_recall" );
				g_EZ2VRManager.TriggerHaptic( pointHand, 0.06f, 150.0f, 0.65f );
				s_squadPulseGesture = EZ2VR_GESTURE_RECALL_WAVE;
				s_squadPulseStart = gpGlobals->realtime;
				s_squadPulseDuration = 0.72f;
				s_squadPulseHand = pointHand;
			}
			else if ( s_squadHitValid )
			{
				char cmdBuf[128];
				V_snprintf( cmdBuf, sizeof( cmdBuf ), "ez2vr_squad_send %.2f %.2f %.2f %.4f %.4f %.4f",
					s_squadRayOrigin.x, s_squadRayOrigin.y, s_squadRayOrigin.z,
					s_squadRayDir.x, s_squadRayDir.y, s_squadRayDir.z );
				engine->ServerCmd( cmdBuf );
				g_EZ2VRManager.TriggerHaptic( pointHand, 0.055f, 170.0f, 0.70f );
				s_squadPulseGesture = EZ2VR_GESTURE_SEND_THRUST;
				s_squadPulseStart = gpGlobals->realtime;
				s_squadPulseDuration = 0.42f;
				s_squadPulseHand = pointHand;
			}
		}
		EZ2VR_CancelSquadCommand();
	}
	return false;
}

void EZ2VR_DrawNVGWorldEffects( const CViewSetup &view )
{
	C_BasePlayer *player = C_BasePlayer::GetLocalPlayer();
	if ( !IsVRNVGActive( player ) )
	{
		if ( s_nvgWasActive )
		{
			s_nvgWasActive = false;
			s_dicyanin.DespawnEntity();
			s_dicyanin.nextSpawnTime = 0.0f;
		}
		return;
	}

	if ( !s_nvgWasActive )
	{
		s_nvgWasActive = true;
		s_dicyanin.nextSpawnTime = gpGlobals->realtime + RandomFloat( 3.5f, 8.0f );
	}

	if ( s_nvgWorldFrame != gpGlobals->framecount )
	{
		s_nvgWorldFrame = gpGlobals->framecount;

		// High-output dual crimson night-vision fill lights so pitch-black rooms & long corridors are crystal clear
		const Vector &headPos = g_EZ2VRManager.GetHeadOrigin();
		Vector headFwd;
		g_EZ2VRManager.GetHeadVectors( &headFwd, nullptr, nullptr );

		// 1. Wide 360-deg close/room NVG ambient amplifier around the player
		if ( dlight_t *dl = effects->CL_AllocDlight( LIGHT_INDEX_TE_DYNAMIC + 64 ) )
		{
			dl->origin = headPos + headFwd * 24.0f;
			dl->radius = 1250.0f;
			dl->color.r = 255;
			dl->color.g = 86;
			dl->color.b = 70;
			dl->color.exponent = 4;
			dl->die = gpGlobals->curtime + 0.12f;
			dl->decay = 0.0f;
			dl->minlight = 0.16f;
		}

		// 2. Forward mid-range corridor illuminator projected downrange along HMD gaze
		trace_t trLight;
		UTIL_TraceLine( headPos, headPos + headFwd * 420.0f, MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &trLight );
		const float fwdDist = MAX( 48.0f, trLight.fraction * 420.0f - 36.0f );
		if ( dlight_t *dlFwd = effects->CL_AllocDlight( LIGHT_INDEX_TE_DYNAMIC + 65 ) )
		{
			dlFwd->origin = headPos + headFwd * fwdDist;
			dlFwd->radius = 1400.0f;
			dlFwd->color.r = 255;
			dlFwd->color.g = 78;
			dlFwd->color.b = 62;
			dlFwd->color.exponent = 4;
			dlFwd->die = gpGlobals->curtime + 0.12f;
			dlFwd->decay = 0.0f;
			dlFwd->minlight = 0.12f;
		}

		UpdateDicyaninGhost( player );
	}

	DrawDicyaninGhost();
}

void EZ2VR_DrawNVGOverlay( const CViewSetup &view )
{
	C_BasePlayer *player = C_BasePlayer::GetLocalPlayer();
	if ( !IsVRNVGActive( player ) || view.width <= 0 || view.height <= 0 )
		return;

	EnsureNVGMaterials();
	if ( !s_nvgModulateMat.IsValid() )
		return;

	const float intensity = clamp( ez2vr_nvg_intensity.GetFloat(), 0.2f, 1.5f );
	const float mix = clamp( intensity, 0.2f, 1.0f );

	bool found = false;
	if ( IMaterialVar *colorVar = static_cast<IMaterial *>( s_nvgModulateMat )->FindVar( "$color", &found, false ) )
	{
		// With $mod2x 1: dst * src * 2.0 -> Red gets full 2.0x night-vision amplification,
		// while G/B stay rich crimson without crushing visibility!
		if ( found )
			colorVar->SetVecValue( 1.0f, 0.50f - 0.26f * mix, 0.46f - 0.28f * mix );
	}

	CMatRenderContextPtr context( materials );
	context->OverrideDepthEnable( true, false );
	context->OverrideAlphaWriteEnable( true, false );

	// 1. 2x Light-amplifying optical red-phosphor filter per stereo eye RT
	context->DrawScreenSpaceRectangle( static_cast<IMaterial *>( s_nvgModulateMat ),
		view.x, view.y, view.width, view.height,
		0, 0, 1, 1, 1, 1 );

	// 2. Clean crimson night-vision floor lift + subtle 28 Hz phosphor shimmer (keeps deep shadows crisp)
	if ( s_nvgLiftMat.IsValid() )
	{
		if ( IMaterialVar *alphaVar = static_cast<IMaterial *>( s_nvgLiftMat )->FindVar( "$alpha", &found, false ) )
		{
			if ( found )
			{
				const float shimmer = 0.005f * sinf( gpGlobals->realtime * 28.0f );
				alphaVar->SetFloatValue( clamp( ( 0.088f + shimmer ) * intensity, 0.02f, 0.16f ) );
			}
		}
		context->DrawScreenSpaceRectangle( static_cast<IMaterial *>( s_nvgLiftMat ),
			view.x, view.y, view.width, view.height,
			0, 0, 1, 1, 1, 1 );
	}

	// 3. Minimal thin outer Combine helmet optic rim (2% edge so peripheral vision stays wide open)
	if ( s_nvgVignetteMat.IsValid() )
	{
		const int borderX = MAX( 3, static_cast<int>( view.width * 0.020f ) );
		const int borderY = MAX( 3, static_cast<int>( view.height * 0.020f ) );
		IMaterial *vig = static_cast<IMaterial *>( s_nvgVignetteMat );
		context->DrawScreenSpaceRectangle( vig, view.x, view.y, view.width, borderY, 0, 0, 1, 1, 1, 1 );
		context->DrawScreenSpaceRectangle( vig, view.x, view.y + view.height - borderY, view.width, borderY, 0, 0, 1, 1, 1, 1 );
		context->DrawScreenSpaceRectangle( vig, view.x, view.y + borderY, borderX, view.height - borderY * 2, 0, 0, 1, 1, 1, 1 );
		context->DrawScreenSpaceRectangle( vig, view.x + view.width - borderX, view.y + borderY, borderX, view.height - borderY * 2, 0, 0, 1, 1, 1, 1 );
	}

	context->OverrideAlphaWriteEnable( false, false );
	context->OverrideDepthEnable( false, false );
}

void EZ2VR_DrawHud()
{
	C_BaseHLPlayer *player = HudPlayer();
	if ( !player || !g_pMatSystemSurface || gHUD.IsHidden( HIDEHUD_HEALTH | HIDEHUD_PLAYERDEAD | HIDEHUD_NEEDSUIT ) )
		return;

	DrawSquadCommandLaser();
	DrawStationaryAmmoPouch( player );

	if ( !s_weapons.IsEmpty() && CanPlace( s_wheelCenter ) )
	{
		if ( !s_wheel )
			s_wheel = new CWeaponWheelPanel;
		const Vector up( 0, 0, 1 );
		VMatrix panelToWorld;
		panelToWorld.Identity();
		panelToWorld.SetBasisVectors( s_wheelRight, up, -s_wheelNormal );
		panelToWorld.SetTranslation( s_wheelCenter + ( up - s_wheelRight ) * ( kWheelWidth * 0.5f ) );
		g_pMatSystemSurface->DrawPanelIn3DSpace( s_wheel->GetVPanel(), panelToWorld, kWheelSize, kWheelSize, kWheelWidth, kWheelWidth );
	}

	const matrix3x4_t *offhand = g_EZ2VRManager.GetHandWorld( 1 - EZ2VR_WeaponHand() );
	if ( offhand )
	{
		const Vector center = WristAnchor( *offhand );
		if ( CanPlace( center ) )
		{
			if ( !s_wrist )
				s_wrist = new CSpatialHudPanel( true );
			const float aux = player->m_HL2Local.m_flSuitPower;
			const wchar_t *squadCue = nullptr;
			bool squadUrgent = false;
			if ( s_squadActive )
			{
				if ( s_squadRecallFired || s_squadTarget == SQUAD_RECALL )
				{
					squadCue = L"RECALL SQUAD";
					squadUrgent = true;
				}
				else if ( s_squadTarget == SQUAD_TARGET_NPC )
				{
					squadCue = L"TARGET / RECRUIT";
					squadUrgent = true;
				}
				else if ( s_squadTarget == SQUAD_SEND )
				{
					squadCue = L"SEND  [TRIG:RECALL]";
					squadUrgent = false;
				}
				else
				{
					squadCue = L"AIM SQUAD POINT";
					squadUrgent = false;
				}
			}
			s_wrist->SetVitals( player->GetHealth(), s_armor,
				IsFinite( aux ) ? static_cast<int>( clamp( aux, 0.0f, 100.0f ) + 0.5f ) : 0,
				player->m_HL2Local.m_iSquadMemberCount,
				player->m_HL2Local.m_iSquadMedicCount,
				player->m_HL2Local.m_fSquadInFollowMode,
				squadCue, squadUrgent,
				player->IsEffectActive( EF_DIMLIGHT ) );
			DrawPanel( *s_wrist, center, kWristWorldWidth );
		}
	}

	C_BaseCombatWeapon *weapon = player->GetActiveWeapon();
	Vector center;
	if ( !GetAmmoAnchor( weapon, center ) || gHUD.IsHidden( HIDEHUD_WEAPONSELECTION ) )
		return;
	const AmmoStatus ammo = ReadAmmo( *player, *weapon );
	if ( ammo.clip < 0 && ammo.reserve < 0 && !ammo.statusCue )
		return;
	if ( !s_ammo )
		s_ammo = new CSpatialHudPanel( false );
	s_ammo->SetAmmo( ammo );
	DrawPanel( *s_ammo, center, kAmmoWorldWidth );
}

void EZ2VR_ReleaseHud()
{
	delete s_wrist;
	delete s_ammo;
	delete s_wheel;
	delete s_pouchPanel;
	s_wheel = nullptr;
	s_pouchPanel = nullptr;
	s_pouch.Reset();
	EZ2VR_CancelWeaponWheel();
	EZ2VR_CancelSquadCommand();
	s_squadPulseGesture = EZ2VR_GESTURE_NONE;
	s_dicyanin.ResetAll();
	s_nvgWasActive = false;
	s_nvgWorldFrame = -1;
	s_nvgModulateMat.Shutdown();
	s_nvgLiftMat.Shutdown();
	s_nvgVignetteMat.Shutdown();
	s_dicyaninMat.Shutdown();
	s_wrist = s_ammo = nullptr;
	s_armor = 0;
	s_holo.Release();
}

void EZ2VR_SetHudArmor( int armor )
{
	s_armor = MAX( 0, armor );
}

bool EZ2VR_HidesHudElement( const char *name )
{
	const bool wrist = !Q_stricmp( name, "CHudHealth" ) || !Q_stricmp( name, "CHudBattery" ) ||
		!Q_stricmp( name, "CHudSuitPower" ) || !Q_stricmp( name, "CHudSquadStatus" );
	const bool ammo = !Q_stricmp( name, "CHudAmmo" );
	if ( !wrist && !ammo )
		return false;
	C_BaseHLPlayer *player = HudPlayer();
	if ( !player || !g_pMatSystemSurface || !g_EZ2VRManager.IsStereoRenderActive() )
		return false;
	if ( wrist )
	{
		const matrix3x4_t *offhand = g_EZ2VRManager.GetHandWorld( 1 - EZ2VR_WeaponHand() );
		return offhand && CanPlace( WristAnchor( *offhand ) );
	}
	C_BaseCombatWeapon *weapon = player->GetActiveWeapon();
	Vector center;
	if ( !GetAmmoAnchor( weapon, center ) )
		return false;
	const AmmoStatus status = ReadAmmo( *player, *weapon );
	return status.clip >= 0 || status.reserve >= 0 || status.statusCue != nullptr;
}
#endif
