#include "cbase.h"

#ifdef EZ2_VR
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "vr_weapon_showcase.h"
#include "filesystem.h"
#include "igamesystem.h"
#include "studio.h"
#include "tier1/utlbuffer.h"
#include "tier2/renderutils.h"
#include "tier0/memdbgon.h"

namespace
{
const char kManifest[] = "vr_weapons_manifest.json";
const char kDevManifest[] = "C:\\VR\\EZ2\\assets\\weapons\\vr_weapons_manifest.json";
const char kModelRoot[] = "models/vr_weapons/";
const char kLeftRoot[] = "models/vr_weapons/left_handed/";
const char kHands[] = "models/vr_weapons/vr_hands.mdl";
const char* const kAxes[] = { "muzzle", "grip", "foregrip", "reloadpoint", "chamber", "hud" };
const int kMaxManifestBytes = 1024 * 1024;

ConVar ez2vr_showcase_axes("ez2vr_showcase_axes", "0", FCVAR_NONE, "Draw weapon showcase attachment axes in both VR eyes.");
ConVar ez2vr_showcase_scale("ez2vr_showcase_scale", "39.37", FCVAR_NONE,
	"Model scale for the next weapon showcase. Default converts the current meter-sized meshes to Source inches; 1 shows native size.",
	true, 0.01f, true, 64.0f);

struct Json
{
	enum Kind { Other, String, Boolean, Object, Array };
	Kind kind = Other;
	bool boolean = false;
	std::string text;
	std::map<std::string, Json> fields;
	std::vector<Json> items;

	const Json* Find(const char* key, Kind type) const
	{
		const auto found = fields.find(key);
		return found != fields.end() && found->second.kind == type ? &found->second : nullptr;
	}
};

class JsonReader
{
public:
	JsonReader(const char* begin, size_t size) : m_begin(begin), m_cursor(begin), m_end(begin + size) {}

	bool Read(Json& value)
	{
		if (m_end - m_cursor >= 3 && !memcmp(m_cursor, "\xef\xbb\xbf", 3))
			m_cursor += 3;
		if (!Value(value, 0))
			return false;
		Space();
		return m_cursor == m_end;
	}

	size_t Offset() const { return m_cursor - m_begin; }

private:
	void Space()
	{
		while (m_cursor != m_end && (*m_cursor == ' ' || *m_cursor == '\r' ||
			*m_cursor == '\n' || *m_cursor == '\t'))
			++m_cursor;
	}

	bool Take(char c)
	{
		if (m_cursor == m_end || *m_cursor != c)
			return false;
		++m_cursor;
		return true;
	}

	bool Literal(const char* text, size_t size)
	{
		if (size > static_cast<size_t>(m_end - m_cursor) || memcmp(m_cursor, text, size))
			return false;
		m_cursor += size;
		return true;
	}

	bool Hex4(unsigned& value)
	{
		value = 0;
		for (int i = 0; i < 4; ++i)
		{
			if (m_cursor == m_end)
				return false;
			const char c = *m_cursor++;
			if (c >= '0' && c <= '9') value = value * 16 + c - '0';
			else if (c >= 'a' && c <= 'f') value = value * 16 + c - 'a' + 10;
			else if (c >= 'A' && c <= 'F') value = value * 16 + c - 'A' + 10;
			else return false;
		}
		return true;
	}

	bool String(std::string& text)
	{
		if (!Take('"'))
			return false;
		while (m_cursor != m_end)
		{
			if (Take('"'))
				return true;
			const unsigned char c = *m_cursor++;
			if (c < 0x20)
				return false;
			if (c != '\\')
			{
				text += static_cast<char>(c);
				continue;
			}
			if (m_cursor == m_end)
				return false;
			const char escape = *m_cursor++;
			switch (escape)
			{
			case '\\': case '"': case '/': text += escape; break;
			case 'b': text += '\b'; break;
			case 'f': text += '\f'; break;
			case 'n': text += '\n'; break;
			case 'r': text += '\r'; break;
			case 't': text += '\t'; break;
			case 'u':
			{
				unsigned code;
				if (!Hex4(code))
					return false;
				if (code >= 0xd800 && code <= 0xdbff)
				{
					unsigned low;
					if (!Literal("\\u", 2) || !Hex4(low) || low < 0xdc00 || low > 0xdfff)
						return false;
					code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
				}
				else if (code >= 0xdc00 && code <= 0xdfff)
					return false;
				if (code < 0x80) text += static_cast<char>(code);
				else
				{
					if (code >= 0x10000) text += static_cast<char>(0xf0 | (code >> 18));
					if (code >= 0x10000) text += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
					else if (code >= 0x800) text += static_cast<char>(0xe0 | (code >> 12));
					if (code >= 0x800) text += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
					else text += static_cast<char>(0xc0 | (code >> 6));
					text += static_cast<char>(0x80 | (code & 0x3f));
				}
				break;
			}
			default: return false;
			}
		}
		return false;
	}

	bool Digits()
	{
		const char* start = m_cursor;
		while (m_cursor != m_end && *m_cursor >= '0' && *m_cursor <= '9')
			++m_cursor;
		return m_cursor != start;
	}

	bool Number()
	{
		Take('-');
		if (!Take('0') && !Digits())
			return false;
		if (Take('.') && !Digits())
			return false;
		if (Take('e') || Take('E'))
		{
			if (!Take('+')) Take('-');
			return Digits();
		}
		return true;
	}

	bool Value(Json& value, int depth)
	{
		Space();
		if (depth > 32 || m_cursor == m_end)
			return false;
		const char token = *m_cursor;
		if (token == '"')
		{
			value.kind = Json::String;
			return String(value.text);
		}
		if (token == 't' || token == 'f')
		{
			value.kind = Json::Boolean;
			value.boolean = token == 't';
			return value.boolean ? Literal("true", 4) : Literal("false", 5);
		}
		if (token == 'n')
			return Literal("null", 4);
		if (token != '{' && token != '[')
			return Number();

		const bool object = token == '{';
		const char close = object ? '}' : ']';
		value.kind = object ? Json::Object : Json::Array;
		++m_cursor;
		Space();
		if (Take(close))
			return true;
		do
		{
			Space();
			if (object)
			{
				std::string key;
				if (!String(key) || value.fields.count(key))
					return false;
				Space();
				if (!Take(':') || !Value(value.fields[key], depth + 1))
					return false;
			}
			else
			{
				value.items.emplace_back();
				if (!Value(value.items.back(), depth + 1))
					return false;
			}
			Space();
		} while (Take(','));
		return Take(close);
	}

	const char* m_begin;
	const char* m_cursor;
	const char* m_end;
};

struct Part
{
	std::string path;
	std::string role;
	std::vector<std::string> attachments;
};

struct Weapon
{
	std::string name;
	Part base;
	std::vector<Part> parts;
};

struct Options
{
	bool left = false;
	bool exploded = false;
	bool hands = false;
	std::string weapon;
};

bool Identifier(const std::string& text)
{
	return !text.empty() && text.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos;
}

std::string ModelPath(std::string path, bool left)
{
	std::replace(path.begin(), path.end(), '\\', '/');
	const std::string mount = "/custom/ez2vr_assets/";
	const size_t prefix = path.find(mount);
	if (prefix != std::string::npos)
		path.erase(0, prefix + mount.size());
	const std::string root = left ? kLeftRoot : kModelRoot;
	if (path.compare(0, root.size(), root) || path.size() >= MAX_PATH || path.size() <= root.size() + 4 ||
		path.compare(path.size() - 4, 4, ".mdl"))
		return {};
	const std::string stem = path.substr(root.size(), path.size() - root.size() - 4);
	if (!Identifier(stem) || stem.compare(0, 3, "vr_") ||
		(left && (stem.size() < 5 || stem.compare(stem.size() - 2, 2, "_l"))))
		return {};
	return path;
}

bool ReadManifest(const Options& options, std::vector<Weapon>& weapons)
{
	CUtlBuffer bytes;
	const char* file = kManifest;
	if (!filesystem->ReadFile(kManifest, "GAME", bytes, kMaxManifestBytes + 1))
	{
		bytes.Clear();
		file = kDevManifest;
		Warning("[EZ2VR] Showcase: '%s' is not readable on GAME; trying %s. Check the custom/* mount.\n", kManifest, file);
		if (!filesystem->ReadFile(file, nullptr, bytes, kMaxManifestBytes + 1))
		{
			Warning("[EZ2VR] Showcase: cannot read '%s'.\n", file);
			return false;
		}
	}
	if (!bytes.TellPut() || bytes.TellPut() > kMaxManifestBytes)
	{
		Warning("[EZ2VR] Showcase: empty or oversized manifest '%s'.\n", file);
		return false;
	}
	Json manifest;
	JsonReader reader(static_cast<const char*>(bytes.Base()), bytes.TellPut());
	if (!reader.Read(manifest))
	{
		Warning("[EZ2VR] Showcase: invalid JSON in '%s' near byte %u.\n", file, static_cast<unsigned>(reader.Offset()));
		return false;
	}
	const Json* scope = manifest.Find("scope", Json::String);
	const Json* models = manifest.Find("models", Json::Array);
	if (!scope || scope->text != "core_ez2" || !models || models->items.empty())
	{
		Warning("[EZ2VR] Showcase: '%s' must contain a nonempty core_ez2 models array.\n", file);
		return false;
	}
	std::string selected = options.weapon;
	std::string alias = "weapon_" + selected;
	if (selected.compare(0, 7, "weapon_") == 0)
	{
		alias = selected;
		selected.erase(0, 7);
	}
	const Json* aliasModel = manifest.Find(alias.c_str(), Json::String);
	std::set<std::string> bases;
	for (const Json& entry : models->items)
	{
		const Json* name = entry.Find("weapon", Json::String);
		const Json* outputs = entry.Find("outputs", Json::Array);
		if (!name || !Identifier(name->text) || !outputs || outputs->items.empty())
		{
			Warning("[EZ2VR] Showcase: invalid weapon entry in '%s'.\n", file);
			return false;
		}
		const bool matchName = selected.empty() || selected == name->text;
		Weapon weapon;
		weapon.name = name->text;
		std::string baseStem;
		std::set<std::string> rightStems, leftStems;
		std::set<std::string> paths;
		for (const Json& output : outputs->items)
		{
			const Json* model = output.Find("model", Json::String);
			const Json* mirrored = output.Find("mirrored", Json::Boolean);
			const Json* attachments = output.Find("attachments", Json::Array);
			const std::string path = model && mirrored ? ModelPath(model->text, mirrored->boolean) : std::string();
			if (path.empty() || !attachments)
			{
				Warning("[EZ2VR] Showcase: invalid model output for '%s' in '%s'.\n", name->text.c_str(), file);
				return false;
			}
			const size_t start = path.rfind('/') + 1;
			const std::string stem = path.substr(start, path.size() - start - (mirrored->boolean ? 6 : 4));
			// The compiler lists the right-handed base first, followed by its parts and then the left variants.
			if (baseStem.empty() && !mirrored->boolean)
				baseStem = stem;
			(mirrored->boolean ? leftStems : rightStems).insert(stem);
			if (mirrored->boolean != options.left)
				continue;
			if (!paths.insert(path).second)
			{
				if (matchName)
					Warning("[EZ2VR] Showcase: %s lists '%s' twice; inspecting the single deployed file.\n", name->text.c_str(), path.c_str());
				continue;
			}
			Part part;
			part.path = path;
			for (const Json& attachment : attachments->items)
			{
				if (attachment.kind != Json::String || attachment.text.empty() ||
					attachment.text.find_first_of("\0\r\n\t", 0, 4) != std::string::npos)
				{
					Warning("[EZ2VR] Showcase: invalid attachment name for '%s'.\n", path.c_str());
					return false;
				}
				part.attachments.push_back(attachment.text);
			}
			if (stem == baseStem)
				weapon.base = std::move(part);
			else if (!baseStem.empty() && stem.compare(0, baseStem.size() + 1, baseStem + "_") == 0)
			{
				part.role = stem.substr(baseStem.size() + 1);
				weapon.parts.push_back(std::move(part));
			}
			else
			{
				Warning("[EZ2VR] Showcase: '%s' does not belong to base '%s'.\n", path.c_str(), baseStem.c_str());
				return false;
			}
		}
		if (!matchName && selected != baseStem.substr(baseStem.empty() ? 0 : 3) &&
			(!aliasModel || aliasModel->text != baseStem))
			continue;
		if (weapon.base.path.empty())
		{
			Warning("[EZ2VR] Showcase: %s | FAILED | %s base variant not listed.\n", name->text.c_str(), options.left ? "left-handed" : "right-handed");
			continue;
		}
		if (options.left)
		{
			for (const std::string& stem : rightStems)
			{
				if (!leftStems.count(stem))
					Warning("[EZ2VR] Showcase: %s | no mirrored %s_l.mdl listed; no right-handed substitution.\n", name->text.c_str(), stem.c_str());
			}
		}
		if (bases.insert(weapon.base.path).second)
			weapons.push_back(std::move(weapon));
	}
	if (weapons.empty())
		Warning("[EZ2VR] Showcase: no matching weapon variants for '%s' in '%s'.\n", options.weapon.empty() ? "core" : options.weapon.c_str(), file);
	return !weapons.empty();
}

bool Attachment(C_BaseAnimating& entity, const char* name, matrix3x4_t& frame)
{
	const int index = entity.LookupAttachment(name);
	return index > 0 && entity.GetAttachment(index, frame);
}

matrix3x4_t RigidFrame(const matrix3x4_t& frame)
{
	matrix3x4_t rigid;
	for (int axis = 0; axis < 3; ++axis)
	{
		Vector direction;
		MatrixGetColumn(frame, axis, direction);
		VectorNormalize(direction);
		MatrixSetColumn(direction, axis, rigid);
	}
	Vector origin;
	MatrixPosition(frame, origin);
	MatrixSetTranslation(origin, rigid);
	return rigid;
}

void Place(C_BaseAnimating& entity, const matrix3x4_t& target, const matrix3x4_t& source, const Vector& offset)
{
	// Source is sampled at zero origin, at the same model scale. Strip basis scale, not anchor translation.
	matrix3x4_t inverse, placement;
	MatrixInvert(RigidFrame(source), inverse);
	ConcatTransforms(RigidFrame(target), inverse, placement);
	Vector origin;
	QAngle angles;
	MatrixAngles(placement, angles, origin);
	entity.SetAbsOrigin(origin + offset);
	entity.SetAbsAngles(angles);
	entity.InvalidateBoneCache();
}

bool BoneFrame(C_BaseAnimating& entity, int bone, matrix3x4_t& frame)
{
	matrix3x4_t bones[MAXSTUDIOBONES];
	if (!entity.SetupBones(bones, ARRAYSIZE(bones), BONE_USED_BY_ANYTHING, gpGlobals->curtime))
		return false;
	MatrixCopy(bones[bone], frame);
	return true;
}

const char* SharedPartBone(C_BaseAnimating& base, C_BaseAnimating& part)
{
	CStudioHdr* header = part.GetModelPtr();
	if (!header)
		return nullptr;
	const int merge = part.LookupAttachment("merge");
	if (merge > 0)
	{
		const char* bone = header->pBone(header->GetAttachmentBone(merge - 1))->pszName();
		if (Q_strnicmp(bone, "ValveBiped.", 11) && base.LookupBone(bone) >= 0)
			return bone;
	}
	for (int i = 0; i < header->numbones(); ++i)
	{
		const char* bone = header->pBone(i)->pszName();
		if ((header->boneFlags(i) & BONE_USED_BY_VERTEX_MASK) &&
			Q_strnicmp(bone, "ValveBiped.", 11) && base.LookupBone(bone) >= 0)
			return bone;
	}
	return nullptr;
}

bool Ballistic(const std::string& role)
{
	return role == "shell" || role == "shellcase" || role == "round" || role == "rebar" || role == "missile";
}

Vector ExplodedOffset(const std::string& role, const Vector& across, const Vector& forward, bool left)
{
	const Vector side = across * (left ? -1.0f : 1.0f);
	if (role == "clip" || role == "reloader") return Vector(0, 0, -7);
	if (role == "foregrip") return Vector(0, 0, -5) + forward * 2;
	if (role == "slide") return Vector(0, 0, 5) - forward * 3;
	if (role == "charginghandle") return Vector(0, 0, 4) + side * 4;
	if (role == "pin" || role == "shellcase") return side * -5;
	if (role == "handle" || role == "detonator") return side * 6;
	if (role == "rebar" || role == "missile") return Vector(0, 0, 7);
	return side * 5;
}

class ShowcaseModel final : public C_BaseAnimating
{
	bool UseResolvedSingleBoneDrawTransform() const override { return true; }
};

class WeaponShowcase final : public CAutoGameSystemPerFrame
{
public:
	WeaponShowcase() : CAutoGameSystemPerFrame("EZ2VRWeaponShowcase") {}

	void Clear()
	{
		for (auto it = m_entities.rbegin(); it != m_entities.rend(); ++it)
		{
			if (C_BaseAnimating* entity = it->Get())
				entity->Release();
		}
		m_entities.clear();
		m_bases.clear();
		m_pending.clear();
		m_models.clear();
	}

	void LevelShutdownPreEntity() override { Clear(); }
	void LevelShutdownPostEntity() override { Clear(); }

	void Start(const Options& options, const Vector& eye, float yaw)
	{
		std::vector<Weapon> weapons;
		if (!ReadManifest(options, weapons))
			return;
		Clear();
		m_options = options;
		m_eye = eye;
		m_yaw = yaw;
		m_scale = ez2vr_showcase_scale.GetFloat();
		m_pending.swap(weapons);
		for (const Weapon& weapon : m_pending)
		{
			RequestModel(weapon.base.path);
			for (const Part& part : weapon.parts)
				RequestModel(part.path);
		}
		if (options.hands)
			RequestModel(kHands);
		Msg("[EZ2VR] Showcase: loading %u weapon(s) from %s (%s%s%s, scale %.2f).\n",
			static_cast<unsigned>(m_pending.size()), kModelRoot, options.left ? "left" : "right",
			options.exploded ? ", exploded" : "", options.hands ? ", hands" : "", m_scale);
	}

	void Update(float) override
	{
		if (m_pending.empty())
			return;
		for (const auto& item : m_models)
		{
			const int index = item.second.Get();
			if (IsDynamicModelIndex(index) && modelinfo->IsDynamicModelLoading(index))
				return;
		}

		MDLCACHE_CRITICAL_SECTION();
		C_BaseAnimating::AutoAllowBoneAccess boneAccess(true, false);
		Vector forward, across;
		AngleVectors(QAngle(0, m_yaw, 0), &forward, &across, nullptr);
		const int count = static_cast<int>(m_pending.size());
		const int columns = (count + 1) / 2;
		Msg("[EZ2VR] Showcase: weapon | base model | load status\n");
		for (int i = 0; i < count; ++i)
		{
			const int row = i / columns;
			const int rowSize = row ? count - columns : columns;
			const float lateral = ((i % columns) - (rowSize - 1) * 0.5f) * 36.0f;
			const Vector origin = m_eye + forward * (count == 1 ? 24.0f : 56.0f + row * 36.0f)
				+ across * lateral - Vector(0, 0, count == 1 ? 12.0f : 24.0f - row * 14.0f);
			QAngle facing;
			VectorAngles(Vector(m_eye.x - origin.x, m_eye.y - origin.y, 0), facing);
			facing.y += 15.0f;
			Build(m_pending[i], origin, facing, forward, across);
		}
		m_pending.clear();
	}

	void DrawAxes()
	{
		if (!ez2vr_showcase_axes.GetBool() || m_bases.empty())
			return;
		C_BaseAnimating::AutoAllowBoneAccess boneAccess(true, false);
		const Color colors[] = { Color(255, 0, 0, 255), Color(0, 255, 0, 255), Color(0, 96, 255, 255) };
		for (const auto& handle : m_bases)
		{
			C_BaseAnimating* base = handle.Get();
			if (!base)
				continue;
			for (const char* anchor : kAxes)
			{
				matrix3x4_t frame;
				if (!Attachment(*base, anchor, frame))
					continue;
				Vector origin;
				MatrixPosition(frame, origin);
				for (int axis = 0; axis < 3; ++axis)
				{
					Vector direction;
					MatrixGetColumn(frame, axis, direction);
					VectorNormalize(direction);
					RenderLine(origin, origin + direction * 2.5f, colors[axis], true);
				}
			}
		}
	}

private:
	void RequestModel(const std::string& path)
	{
		auto inserted = m_models.emplace(path, CRefCountedModelIndex());
		if (!inserted.second)
			return;
		if (!filesystem->FileExists(path.c_str(), "GAME"))
		{
			Warning("[EZ2VR] Showcase: missing '%s' on GAME. Check the custom/* mount and installed model set.\n", path.c_str());
			return;
		}
		inserted.first->second.Set(modelinfo->RegisterDynamicModel(path.c_str(), true));
	}

	C_BaseAnimating* Spawn(const Part& part)
	{
		const auto found = m_models.find(part.path);
		const int index = found == m_models.end() ? -1 : found->second.Get();
		const model_t* model = index != -1 ? modelinfo->GetModel(index) : nullptr;
		const char* loadedPath = model ? modelinfo->GetModelName(model) : nullptr;
		if (!loadedPath || Q_stricmp(loadedPath, part.path.c_str()) || !modelinfo->GetStudiomodel(model))
			return nullptr;

		C_BaseAnimating* entity = new ShowcaseModel;
		if (!entity->InitializeAsClientEntityByIndex(index, RENDER_GROUP_OPAQUE_ENTITY))
		{
			entity->Release();
			return nullptr;
		}
		entity->DontRecordInTools();
		entity->SetSolid(SOLID_NONE);
		const int idle = entity->LookupSequence("idle");
		entity->SetSequence(idle >= 0 ? idle : 0);
		entity->SetModelScale(m_scale);
		for (const std::string& attachment : part.attachments)
		{
			if (entity->LookupAttachment(attachment.c_str()) <= 0)
				Warning("[EZ2VR] Showcase: '%s' is missing manifest attachment '%s'.\n", part.path.c_str(), attachment.c_str());
		}
		m_entities.emplace_back(entity);
		return entity;
	}

	void DiscardLast(C_BaseAnimating& entity)
	{
		m_entities.pop_back();
		entity.Release();
	}

	bool Assemble(C_BaseAnimating& base, C_BaseAnimating& part, const std::string& role, const Vector& offset)
	{
		matrix3x4_t target, source;
		if (const char* bone = SharedPartBone(base, part))
		{
			if (!m_options.exploded)
			{
				part.FollowEntity(&base, true);
				Msg("OK | bonemerge (%s)\n", bone);
				return true;
			}
			if (BoneFrame(base, base.LookupBone(bone), target) && BoneFrame(part, part.LookupBone(bone), source))
			{
				Place(part, target, source, offset);
				Msg("OK | exploded from bonemerge (%s)\n", bone);
				return true;
			}
		}
		const char* anchors[] = { role.c_str(), "merge", "reloadpoint" };
		for (const char* anchor : anchors)
		{
			if (Attachment(base, anchor, target) &&
				(Attachment(part, anchor, source) || Attachment(part, "merge", source)))
			{
				Place(part, target, source, offset);
				Msg("OK | %sattachment (%s)\n", m_options.exploded ? "exploded from " : "", anchor);
				return true;
			}
		}
		return false;
	}

	void Round(const Part& part, C_BaseAnimating& parent, const char* anchor, bool inClip, const Vector& offset)
	{
		matrix3x4_t target, source;
		const char* targetName = anchor;
		if (!Attachment(parent, targetName, target))
		{
			if (inClip || !Attachment(parent, "reloadpoint", target))
			{
				Warning("FAILED (missing %s%s)\n", anchor, inClip ? "" : " and reloadpoint");
				return;
			}
			targetName = "reloadpoint";
		}
		C_BaseAnimating* round = Spawn(part);
		if (!round)
		{
			Warning("FAILED (missing or invalid studio model)\n");
			return;
		}
		const char* sourceName = "chamber";
		if (!Attachment(*round, sourceName, source))
		{
			sourceName = "merge";
			if (!Attachment(*round, sourceName, source))
			{
				sourceName = "model origin";
				SetIdentityMatrix(source);
			}
		}
		Place(*round, target, source, offset);
		Msg("OK | %sattachment (%s -> %s%s)%s\n", m_options.exploded ? "exploded from " : "", sourceName,
			inClip ? "clip." : "", targetName, targetName != anchor ? " [missing chamber; used reloadpoint]" : "");
	}

	void Build(const Weapon& weapon, const Vector& origin, const QAngle& facing, const Vector& forward, const Vector& across)
	{
		C_BaseAnimating* base = Spawn(weapon.base);
		Msg("  %s | %s | %s\n", weapon.name.c_str(), weapon.base.path.c_str(), base ? "OK" : "FAILED");
		if (!base)
			return;
		m_bases.emplace_back(base);
		const studiohdr_t* studio = modelinfo->GetStudiomodel(base->GetModel());
		Vector center;
		VectorRotate((studio->hull_min + studio->hull_max) * (0.5f * m_scale), facing, center);
		base->SetAbsOrigin(origin - center);
		base->SetAbsAngles(facing);
		base->InvalidateBoneCache();
		C_BaseAnimating* clip = nullptr;
		for (const Part& part : weapon.parts)
		{
			if (Ballistic(part.role))
				continue;
			C_BaseAnimating* entity = Spawn(part);
			Msg("    %s | ", part.path.c_str());
			if (!entity)
				Warning("FAILED (missing or invalid studio model)\n");
			else if (!Assemble(*base, *entity, part.role, m_options.exploded ?
				ExplodedOffset(part.role, across, forward, m_options.left) : vec3_origin))
			{
				Warning("FAILED (no shared part bone or matching %s/merge/reloadpoint attachment)\n", part.role.c_str());
				DiscardLast(*entity);
			}
			else if (part.role == "clip")
				clip = entity;
		}
		for (const Part& part : weapon.parts)
		{
			if (!Ballistic(part.role))
				continue;
			const Vector offset = m_options.exploded ? ExplodedOffset(part.role, across, forward, m_options.left) : vec3_origin;
			Msg("    %s [base] | ", part.path.c_str());
			Round(part, *base, "chamber", false, offset);
			if (clip)
			{
				Msg("    %s [clip] | ", part.path.c_str());
				Round(part, *clip, "top_round", true, offset);
			}
		}
		if (m_options.hands)
		{
			C_BaseAnimating* hands = Spawn(Part{ kHands, {}, {} });
			Msg("    %s | ", kHands);
			if (!hands)
				Warning("FAILED (missing or invalid studio model)\n");
			else if (hands->LookupBone("ValveBiped.Bip01_R_Hand") < 0 ||
				hands->LookupBone("ValveBiped.Bip01_L_Hand") < 0 ||
				base->LookupBone("ValveBiped.Bip01_R_Hand") < 0 ||
				base->LookupBone("ValveBiped.Bip01_L_Hand") < 0)
			{
				Warning("FAILED (missing matching ValveBiped hand bones)\n");
				DiscardLast(*hands);
			}
			else
			{
				hands->FollowEntity(base, true);
				Msg("OK | bonemerge (ValveBiped hands)\n");
			}
		}
	}

	Options m_options;
	Vector m_eye;
	float m_yaw = 0.0f;
	float m_scale = 1.0f;
	std::vector<Weapon> m_pending;
	std::map<std::string, CRefCountedModelIndex> m_models;
	std::vector<CHandle<C_BaseAnimating>> m_entities;
	std::vector<CHandle<C_BaseAnimating>> m_bases;
};

WeaponShowcase g_showcase;
}

void EZ2VR_ClearWeaponShowcase()
{
	g_showcase.Clear();
}

void EZ2VR_DrawWeaponShowcaseAxes()
{
	g_showcase.DrawAxes();
}

CON_COMMAND(trybuildingweapons, "Inspect the client-side VR weapon assembly gallery: [core|weapon] [left] [exploded] [hands], or clear.")
{
	if (args.ArgC() == 2 && !Q_stricmp(args[1], "clear"))
	{
		g_showcase.Clear();
		Msg("[EZ2VR] Showcase cleared.\n");
		return;
	}
	Options options;
	bool core = false;
	for (int i = 1; i < args.ArgC(); ++i)
	{
		const char* arg = args[i];
		if (!Q_stricmp(arg, "left")) options.left = true;
		else if (!Q_stricmp(arg, "exploded")) options.exploded = true;
		else if (!Q_stricmp(arg, "hands")) options.hands = true;
		else if (!Q_stricmp(arg, "core") && options.weapon.empty()) core = true;
		else if (!core && options.weapon.empty() && Q_stricmp(arg, "clear") && Identifier(arg)) options.weapon = arg;
		else
		{
			Warning("Usage: trybuildingweapons [core|weapon] [left] [exploded] [hands], or trybuildingweapons clear\n");
			return;
		}
	}
	C_BasePlayer* player = C_BasePlayer::GetLocalPlayer();
	if (!player || !engine->IsInGame() || engine->IsLevelMainMenuBackground())
	{
		Warning("[EZ2VR] Showcase: load a gameplay map before spawning the rack.\n");
		return;
	}
	QAngle view;
	engine->GetViewAngles(view);
	g_showcase.Start(options, player->EyePosition(), view.y);
}

#endif
