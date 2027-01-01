// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// A program ReSaver Plus runs for itself (the Papyrus compiler, resaverpp-cli) ends with it: Mod Organizer stays locked until
// every program started from it is gone. Programs the user opens (a folder, a file) are not tied.
#pragma once

#ifdef _WIN32
#	include <windows.h>

namespace ess
{
	inline void EndWithUs(HANDLE a_process)
	{
		// one job for all of them, closed by Windows when this process ends in any way
		static const HANDLE job = [] {
			const HANDLE                         j = CreateJobObjectW(nullptr, nullptr);
			JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
			li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
			if (j) {
				SetInformationJobObject(j, JobObjectExtendedLimitInformation, &li, sizeof(li));
			}
			return j;
		}();
		if (job) {
			AssignProcessToJobObject(job, a_process);  // (fails on Windows 7 inside Mod Organizer's job: as before then)
		}
	}
}
#endif
