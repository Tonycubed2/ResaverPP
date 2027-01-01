#pragma once

// Version 32: what the player's own plugins say about quests, read inside the running game, so "Ask the AI" on the F1 page
// knows what every stage does without ReSaver Plus. It is ReSaver Plus's own quest_info (../src/core/QuestInfo), fed with
// the game's load order and the game's own files (loose or in archives, as the game itself finds them).
// The plugins are read on the first question, once per game session, on the thread that asks (a few seconds).
// Both functions: call from a worker thread; they wait for the game's main thread.
namespace QuestBook
{
	struct Ask
	{
		std::string text;
		int         stage = -1;
		bool        detail = false, scripts = false;
	};
	// a quest by name, editor ID or form ID: stages, objectives, aliases, scenes, items, and where it stands now
	std::string Quest(const Ask& a_ask, bool& a_error);
	// who says this subtitle: the quest, the scene and its phase
	std::string Line(const std::string& a_text, bool& a_error);
	// items, NPCs, quests, spells... whose name or editor ID contains the text
	std::string Find(const std::string& a_text, std::size_t a_max, bool& a_error);
}
