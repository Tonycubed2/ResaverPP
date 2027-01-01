#pragma once

// Version 31: what goes on around the player, for "Ask the AI" (here and in ReSaver Plus), so the player can say "restart
// this scene" or "move this quest on" without knowing any name or form ID.
namespace Nearby
{
	// The player's place, the people near by (their scene, package and the quest aliases they fill), the trigger boxes and
	// objects near by that belong to quests, and every quest that has something here, the likeliest first: stages,
	// objectives with the distance to their targets, scenes (playing or not, phase, each actor and what is wrong with it).
	// Main thread; it only reads.
	std::string Look(float a_radius, std::size_t a_quests);

	// Where a quest stands in the running game (stages done, objectives, scenes near by, people). Main thread; only reads.
	std::string QuestNow(RE::FormID a_quest);

	// One scene, in full (main thread; only reads)
	std::string Scene(RE::FormID a_scene);

	// Papyrus Scene.Stop / Scene.Start / Scene.ForceStart. a_what: start, stop, force (stops what its actors play), restart
	// (Stop, then ForceStart). Call from a worker thread: it waits for the game. Returns one line: what happened.
	// skip (version 33): on to the next phase, or to a_phase (from 1); finish: through every phase that is left to the scene's
	// end. The phases end the game's own way, so each one's script fragment runs (that is where a scene moves its quest on).
	// resume (version 34): a scene that was cut off goes on in the phase it was in (SceneWatch), or in a_phase; it waits for a
	// fight to end first. The phases before it do not run again, nor do their scripts.
	std::string SceneDo(RE::FormID a_scene, const std::string& a_what, std::uint32_t a_phase = 0);
}
