// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: gives the memory the C allocator keeps after decoded previews were freed back to the system (SPEC §10).
// Scrolling makes and frees a decoded tile every few milliseconds; macOS's allocator keeps the freed blocks of ~1 MB
// dirty for reuse, which counts against the app's footprint. macOS: malloc_zone_pressure_relief; Linux (glibc):
// malloc_trim; Windows: _heapmin. On a worker thread, at most every two seconds.

#pragma once

namespace ncp::media::MemoryTrim {

/// Asks for a release soon (thread-safe, cheap to call often).
void soon();
/// Releases now on this thread; returns the bytes given back where the platform says (else 0).
long long now();

} // namespace ncp::media::MemoryTrim
