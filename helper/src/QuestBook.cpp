#include "PCH.h"
#include "QuestBook.h"

#include "Game.h"
#include "Nearby.h"

#undef GetObject

#include <array>

#include "core/PluginDB.h"
#include "core/QuestInfo.h"

namespace QuestBook
{
	namespace
	{
		std::mutex                     g_lock;
		std::unique_ptr<ess::PluginDB> g_db;

		// a file under Data as the game finds it: loose, else in the archives (main thread)
		std::vector<std::uint8_t> GameFile(const std::string& a_path)
		{
			std::vector<std::uint8_t>    out;
			RE::BSResourceNiBinaryStream s(a_path);
			if (!s.good()) {
				return out;
			}
			RE::NiBinaryStream::BufferInfo info{};
			s.get_info(info);
			if (!info.totalSize || info.totalSize > 64u * 1024 * 1024) {
				return out;
			}
			out.resize(info.totalSize);
			if (!s.read(reinterpret_cast<char*>(out.data()), info.totalSize)) {
				out.clear();
			}
			return out;
		}

		const ess::PluginDB* Db(std::string& a_why)
		{
			std::scoped_lock l(g_lock);
			if (g_db) {
				return g_db.get();
			}
			ess::PluginDB::Input in;
			in.questsOnly = true;
			auto lists = std::make_shared<std::array<std::vector<std::string>, 2>>();
			auto lang = std::make_shared<std::string>();
			if (!Game::RunOnMain([lists, lang] {
					auto* dh = RE::TESDataHandler::GetSingleton();
					if (!dh) {
						return;
					}
					auto put = [](std::vector<std::string>& a_v, std::size_t a_i, std::string_view a_name) {
						if (a_i < 4096) {
							if (a_v.size() <= a_i) {
								a_v.resize(a_i + 1);
							}
							a_v[a_i] = a_name;
						}
					};
					for (const auto* f : dh->files) {  // every plugin the game knows; the ones not loaded have index 0xFF
						if (!f || f->GetCompileIndex() == 0xFF) {
							continue;
						}
						if (f->GetCompileIndex() == 0xFE) {
							put((*lists)[1], f->GetSmallFileCompileIndex(), f->GetFilename());
						} else {
							put((*lists)[0], f->GetCompileIndex(), f->GetFilename());
						}
					}
					if (const auto* ini = RE::INISettingCollection::GetSingleton()) {
						if (const auto* set = const_cast<RE::INISettingCollection*>(ini)->GetSetting("sLanguage:General"); set && set->GetType() == RE::Setting::Type::kString && set->data.s) {
							*lang = set->data.s;
						}
					}
				})) {
				a_why = "the game is busy (it did not answer in time)";
				return nullptr;
			}
			in.full = (*lists)[0];
			in.lite = (*lists)[1];
			if (in.full.empty()) {
				a_why = "the game's load order is not known yet";
				return nullptr;
			}
			if (!lang->empty()) {
				in.language = *lang;
			}
			in.findPlugin = [](const std::string& a_name) -> std::optional<std::filesystem::path> {
				if (a_name.empty()) {
					return std::nullopt;
				}
				return std::filesystem::path("Data") / a_name;
			};
			in.readAsset = [](const std::string& a_path) {
				auto d = std::make_shared<std::vector<std::uint8_t>>();
				Game::RunOnMain([d, a_path] { *d = GameFile(a_path); });
				return *d;
			};
			const auto              t = std::chrono::steady_clock::now();
			auto                    db = std::make_unique<ess::PluginDB>();
			ess::PluginDB::Progress progress;
			db->load(in, progress);
			db->loadLines(in, progress);
			spdlog::info("Quest book: {} plugins read ({} full, {} light in the load order; {} not found, {} with errors), {} quests, {} scenes, {} dialogue topics, {} forms, language {}, {} ms",
				db->pluginsRead, in.full.size(), in.lite.size(), db->missing.size(), db->errors.size(), db->questDefs().size(), db->scenes().size(), db->topics().size(), db->size(), in.language,
				std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count());
			for (std::size_t i = 0; i < db->errors.size() && i < 10; ++i) {
				spdlog::warn("Quest book: {}", db->errors[i]);
			}
			if (db->questDefs().empty()) {
				a_why = "no plugin could be read (see ReSaverHelper.log)";
				return nullptr;
			}
			g_db = std::move(db);
			return g_db.get();
		}

		// a form the plugins' names do not cover: a placed reference
		std::string LiveName(std::uint32_t a_id)
		{
			auto* form = RE::TESForm::LookupByID(a_id);
			if (!form) {
				return {};
			}
			std::string o = form->GetFormEditorID() ? form->GetFormEditorID() : "";
			if (auto* ref = form->AsReference()) {
				const char* n = ref->GetDisplayFullName();
				if (n && *n) {
					o += (o.empty() ? "'" : " '") + std::string(n) + "'";
				}
			}
			return o + (o.empty() ? "[" : " [") + std::string(RE::FormTypeToString(form->GetFormType())) + "]";
		}
	}

	std::string Quest(const Ask& a_ask, bool& a_error)
	{
		std::string why;
		const auto* db = Db(why);
		if (!db) {
			a_error = true;
			return why;
		}
		auto out = std::make_shared<std::string>();
		if (!Game::RunOnMain([out, db, a_ask] {
				ess::questinfo::Options o;
				o.stage = a_ask.stage;
				o.detail = a_ask.detail;
				o.fullScripts = a_ask.scripts;
				o.readPex = [](const std::string& a_script) { return GameFile("scripts\\" + a_script + ".pex"); };
				o.formName = LiveName;
				o.now = [](std::uint32_t a_id) { return "NOW, IN THE RUNNING GAME:\n" + Nearby::QuestNow(a_id); };
				*out = ess::questinfo::Answer(*db, a_ask.text, o);
			})) {
			a_error = true;
			return "the game is busy (it did not answer in time)";
		}
		return *out;
	}

	std::string Line(const std::string& a_text, bool& a_error)
	{
		std::string why;
		const auto* db = Db(why);
		if (!db) {
			a_error = true;
			return why;
		}
		return ess::questinfo::FindLine(*db, a_text);
	}

	std::string Find(const std::string& a_text, std::size_t a_max, bool& a_error)
	{
		std::string why;
		const auto* db = Db(why);
		if (!db) {
			a_error = true;
			return why;
		}
		std::string o;
		for (const auto id : db->search(a_text, a_max)) {
			o += std::format("{:08X}  {}  <{}>\n", id, db->describe(id), db->pluginName(*db->find(id)));
		}
		return o.empty() ? "nothing found for \"" + a_text + "\" among items, NPCs, quests, spells, perks, factions, locations and the like" : o;
	}
}
