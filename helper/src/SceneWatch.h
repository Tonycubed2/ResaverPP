#pragma once

// Version 34: remembers the scenes that were cut off (by a fight, a conversation, a script...), because the game forgets them at
// once: a stopped scene is the same to it as one that never ran. So a scene can go on where it stopped ("resume").
//
// How a scene ends (SkyrimSE.exe 1.6.1170, BGSScene 24140 (scene, false)): when its last phase is done, the scene's update counts
// the phase up to the number of phases and calls it; everything else that ends a scene calls it with the phase still below that.
// The function is hooked at its entry and only looked at. Where the entry is not the known one (Skyrim 1.5.97, VR, or another
// plugin's hook), the scenes are looked at twice a second instead, which can miss very short phases.
namespace SceneWatch
{
	struct Cut
	{
		RE::FormID    scene = 0, quest = 0;
		std::uint32_t phase = 0, phases = 0;  // from 0: the phase it was in
		int           stage = 0;              // its quest's stage at that moment
		float         day = 0;                // game days passed
		std::int64_t  when = 0;               // real time (unix)
		std::string   why;
		bool          questScene = false;  // of a quest with objectives or a type; else town talk, follower banter...
		bool          sure = true;         // false: seen by looking twice a second only
	};

	void Install();                    // after the game data is loaded
	void OnPreLoad();                  // a save is about to be loaded
	void OnLoaded();                   // a save was loaded: the cut-off scenes of this character up to this game time come back
	std::vector<Cut> List();           // newest first, without those that play now or whose quest has ended. Main thread.
	std::optional<Cut> Find(RE::FormID a_scene);
	void             Forget(RE::FormID a_scene);
	std::string      Text(std::size_t a_max);  // the list in words (main thread); "" when empty
	bool             Hooked();
}
