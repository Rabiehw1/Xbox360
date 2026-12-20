// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include <iosfwd>

namespace xe::memory {

// Caller must stop all writers, including GPU and pending I/O, first.
// Encodes the backing section of Memory::mapping_handle(), independent of
// host addresses and guest page protections. Heap metadata is separate.
bool WriteGuestBacking(void* mapping, std::ostream& out);

// Returns a new, isolated Windows section handle, owned by the caller.
// Invalid or incomplete images leave the running machine untouched.
void* ReadGuestBacking(std::istream& in);
bool CopyGuestBacking(void* destination, void* source);

}  // namespace xe::memory
