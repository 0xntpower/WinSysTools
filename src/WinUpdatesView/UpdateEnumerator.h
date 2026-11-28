// UpdateEnumerator.h -- reads the Windows Update history through the Windows
// Update Agent COM API, the original's default data source (LoadFrom = 1).
#pragma once
#include "UpdateRecord.h"
#include "../common/ScanResult.h"
#include <vector>

// Queries the local machine's update history via the WUA API and returns one
// UpdateRecord per IUpdateHistoryEntry. Mirrors sub_140015348 in the binary:
// CoCreateInstance(CLSID_UpdateSearcher) -> GetTotalHistoryCount -> QueryHistory,
// then reads the same set of fields from each entry.
//
// A failed WUA step is in error and where (A-M5), the rows read so far in
// items. COM must already be initialised on the calling thread.
[[nodiscard]] rews::ScanResult<UpdateRecord> EnumerateUpdateHistory();
