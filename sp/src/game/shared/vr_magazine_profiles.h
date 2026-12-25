#ifndef EZ2VR_MAGAZINE_PROFILES_H
#define EZ2VR_MAGAZINE_PROFILES_H

#ifdef EZ2_VR
#include "vr_base_weapon.h"

enum EZ2VR_MagazineKind
{
	EZ2VR_MAG_NONE = -1,
	EZ2VR_MAG_PISTOL,
	EZ2VR_MAG_SMG1,
	EZ2VR_MAG_SMG2,
	EZ2VR_MAG_AR2,
	EZ2VR_MAG_SHOTGUN,
	EZ2VR_MAG_CROSSBOW,
	EZ2VR_MAG_RPG,
	EZ2VR_MAG_357,
	EZ2VR_MAG_GRENADE,
	EZ2VR_MAG_SLAM,
};

struct EZ2VR_MagazineProfile
{
	EZ2VR_MagazineKind kind;
	const char *classname;
	const char *model;
	float halfHeight;
	bool requiresRack;
	// Model-space XYZ offsets from weapon_root (grip) on the compiled EZ2 VR models (+X forward, +Y left, +Z up).
	float magForward, magLeft, magUp;
	float rackForward, rackLeft, rackUp;
	int roundsPerDraw;
	const char *spentModel;
	const char *liveModel;
	const char *physModel;
	float rackTravel;
};

inline const EZ2VR_MagazineProfile *EZ2VR_FindMagazineProfile( const char *classname )
{
	if ( !classname || !classname[0] )
		return nullptr;
	static const EZ2VR_MagazineProfile profiles[] =
	{
		{ EZ2VR_MAG_PISTOL, "weapon_pistol", "models/weapons/vr_mags/vr_pistol_mag.mdl", 3.2f, true,
			0.0f, 0.0f, -3.200f,  2.199f, 0.184f, 4.086f, 0,
			nullptr, "models/weapons/vr_mags/vr_pistol_round.mdl",
			"models/vr_weapons/vr_pistol.mdl", 2.624f },
		{ EZ2VR_MAG_SMG1, "weapon_smg1", "models/weapons/vr_mags/vr_smg1_mag.mdl", 3.2f, true,
			1.079f, 0.0f, -2.505f, -6.825f, 0.010f, 5.346f, 0,
			nullptr, "models/weapons/vr_mags/vr_pistol_round.mdl",
			"models/vr_weapons/vr_smg1.mdl", 3.100f },
		{ EZ2VR_MAG_SMG2, "weapon_smg2", "models/weapons/vr_mags/vr_smg2_mag.mdl", 3.2f, true,
			8.052f, 0.0f, -0.976f, 13.298f, 1.464f, 7.137f, 0,
			nullptr, "models/weapons/vr_mags/vr_pistol_round.mdl",
			"models/vr_weapons/vr_smg2.mdl", 3.172f },
		{ EZ2VR_MAG_AR2, "weapon_ar2", "models/weapons/vr_mags/vr_ar2_cell.mdl", 3.2f, false,
			12.078f, 1.891f, 2.440f,  4.262f, -0.366f, 8.377f, 0,
			nullptr, nullptr,
			"models/vr_weapons/vr_ar2.mdl", 3.904f },
		{ EZ2VR_MAG_AR2, "weapon_ar2_proto", "models/weapons/vr_mags/vr_ar2_cell.mdl", 3.2f, true,
			12.078f, 1.891f, 2.440f, 19.018f, 1.386f, 5.561f, 0,
			nullptr, nullptr,
			"models/vr_weapons/vr_ar2_proto.mdl", 3.904f },
		{ EZ2VR_MAG_NONE, "weapon_pulsepistol", nullptr, 0.0f, true,
			0.0f, 0.0f, 0.0f,  2.327f, 0.184f, 4.150f, 0,
			nullptr, nullptr,
			"models/vr_weapons/vr_pulsepistol.mdl", 2.880f },
		{ EZ2VR_MAG_SHOTGUN, "weapon_shotgun", "models/weapons/vr_mags/vr_shotgun_shell.mdl", 1.0f, true,
			4.722f, 0.0f, 2.510f, 17.846f, 0.040f, 3.569f, 1,
			"models/weapons/vr_mags/vr_shotgun_hull.mdl", "models/weapons/vr_mags/vr_shotgun_shell.mdl",
			"models/vr_weapons/vr_shotgun.mdl", 6.552f },
		{ EZ2VR_MAG_CROSSBOW, "weapon_crossbow", "models/weapons/vr_mags/vr_crossbow_bolt.mdl", 1.0f, true,
			16.800f, 0.0f, 4.901f, 14.375f, 0.0f, 4.839f, 1,
			nullptr, nullptr,
			"models/vr_weapons/vr_crossbow.mdl", 11.040f },
		{ EZ2VR_MAG_RPG, "weapon_rpg", "models/weapons/vr_mags/vr_rpg_rocket.mdl", 2.2f, false,
			17.219f, 0.0f, 7.656f,  0.0f, 0.0f, 0.0f, 1,
			nullptr, nullptr,
			"models/vr_weapons/vr_rpg.mdl", 0.0f },
		{ EZ2VR_MAG_357, "weapon_357", "models/weapons/vr_mags/vr_357_speedloader.mdl", 1.3f, false,
			4.079f, 1.908f, 2.146f,  0.0f, 0.0f, 0.0f, 6,
			"models/weapons/vr_mags/vr_357_case.mdl", "models/weapons/vr_mags/vr_357_round.mdl",
			"models/vr_weapons/vr_357.mdl", 0.0f },
		{ EZ2VR_MAG_GRENADE, "weapon_frag", nullptr, 0.0f, false,
			0.0f, 0.0f, 0.0f,  0.203f, 1.873f, 5.454f, 0,
			nullptr, nullptr,
			"models/vr_weapons/vr_frag.mdl", 5.670f },
		{ EZ2VR_MAG_GRENADE, "weapon_hopwire", nullptr, 0.0f, false,
			0.0f, 0.0f, 0.0f,  0.537f, -2.097f, 3.942f, 0,
			nullptr, nullptr,
			"models/vr_weapons/vr_hopwire.mdl", 5.670f },
		{ EZ2VR_MAG_GRENADE, "weapon_endgame", nullptr, 0.0f, false,
			0.0f, 0.0f, 0.0f,  0.537f, -2.097f, 3.942f, 0,
			nullptr, nullptr,
			"models/vr_weapons/vr_hopwire.mdl", 5.670f },
		{ EZ2VR_MAG_SLAM, "weapon_slam", nullptr, 0.0f, false,
			0.0f, 0.0f, 0.0f,  0.418f, -0.185f, 4.192f, 0,
			nullptr, nullptr,
			"models/vr_weapons/vr_slam.mdl", 0.0f },
	};
	for ( const auto &profile : profiles )
		if ( !Q_stricmp( profile.classname, classname ) )
			return &profile;
	return nullptr;
}

constexpr float EZ2VR_RACK_GRAB_RADIUS = 5.5f;
constexpr int EZ2VR_PULSE_SHOT_COST = 10;
constexpr float EZ2VR_PULSE_VENT_TRAVEL = 2.25f;
constexpr int EZ2VR_PULSE_VENT_STEPS = 255;
constexpr char EZ2VR_PULSE_PILOT_MODEL[] = "models/vr_weapons/vr_pulsepistol.mdl";
#endif

#endif
