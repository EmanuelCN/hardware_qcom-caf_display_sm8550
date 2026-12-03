/*
 * Copyright (c) 2018-2021 The Linux Foundation. All rights reserved.
 *
 * Copyright (c) 2022 Qualcomm Innovation Center, Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *    * Redistributions of source code must retain the above copyright
 *      notice, this list of conditions and the following disclaimer.
 *    * Redistributions in binary form must reproduce the above
 *      copyright notice, this list of conditions and the following
 *      disclaimer in the documentation and/or other materials provided
 *      with the distribution.
 *    * Neither the name of The Linux Foundation. nor the names of its
 *      contributors may be used to endorse or promote products derived
 *      from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED "AS IS" AND ANY EXPRESS OR IMPLIED
 * WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
 * BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
 * OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN
 * IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "QtiAllocator.h"

#include <aidl/android/hardware/graphics/allocator/AllocationError.h>
#include <aidl/android/hardware/graphics/allocator/AllocationResult.h>
#include <aidlcommonsupport/NativeHandle.h>
#include <log/log.h>

#include <limits>
#include <utility>
#include <vector>

namespace vendor {
namespace qti {
namespace hardware {
namespace display {
namespace allocator {
namespace V4_0 {
namespace implementation {

using aidl::android::hardware::graphics::allocator::AllocationError;
using aidl::android::hardware::graphics::allocator::AllocationResult;
using ::android::hardware::hidl_handle;
using ::android::hardware::Void;
using ::android::hardware::graphics::mapper::V4_0::Error;

static Error ToHidlError(const ndk::ScopedAStatus &status) {
  if (status.isOk()) {
    return Error::NONE;
  }

  if (status.getExceptionCode() == EX_SERVICE_SPECIFIC) {
    switch (static_cast<AllocationError>(status.getServiceSpecificError())) {
      case AllocationError::BAD_DESCRIPTOR:
        return Error::BAD_DESCRIPTOR;
      case AllocationError::NO_RESOURCES:
        return Error::NO_RESOURCES;
      case AllocationError::UNSUPPORTED:
        return Error::UNSUPPORTED;
    }
  }

  return Error::NO_RESOURCES;
}

QtiAllocator::QtiAllocator(
    std::shared_ptr<aidl::android::hardware::graphics::allocator::impl::QtiAllocatorAIDL>
        allocator)
    : allocator_(std::move(allocator)) {}

Return<void> QtiAllocator::allocate(const hidl_vec<uint8_t> &descriptor, uint32_t count,
                                    allocate_cb hidl_cb) {
  if (count > static_cast<uint32_t>(std::numeric_limits<int32_t>::max())) {
    hidl_cb(Error::NO_RESOURCES, 0, hidl_vec<hidl_handle>());
    return Void();
  }

  // The AIDL allocator decodes the same HIDL-encoded descriptor (QtiMapper::Decode).
  AllocationResult result;
  auto status = allocator_->allocate(std::vector<uint8_t>(descriptor.begin(), descriptor.end()),
                                     static_cast<int32_t>(count), &result);
  auto err = ToHidlError(status);
  // Some failures (e.g. BAD_BUFFER) come back as success without buffers on the AIDL side.
  if (err == Error::NONE && result.buffers.size() != count) {
    ALOGE("%s: got %zu of %u buffers", __FUNCTION__, result.buffers.size(), count);
    err = Error::NO_RESOURCES;
  }
  if (err != Error::NONE) {
    hidl_cb(err, 0, hidl_vec<hidl_handle>());
    return Void();
  }

  // The native handles borrow the fds owned by result; they are delete-only.
  std::vector<native_handle_t *> handles;
  handles.reserve(count);
  hidl_vec<hidl_handle> hidl_buffers(count);
  for (uint32_t i = 0; i < count; i++) {
    native_handle_t *handle = ::android::makeFromAidl(result.buffers[i]);
    if (handle == nullptr) {
      err = Error::NO_RESOURCES;
      break;
    }
    handles.push_back(handle);
    hidl_buffers[i].setTo(handle, false /* shouldOwn */);
  }

  if (err == Error::NONE) {
    hidl_cb(Error::NONE, static_cast<uint32_t>(result.stride), hidl_buffers);
  } else {
    hidl_cb(err, 0, hidl_vec<hidl_handle>());
  }

  for (auto handle : handles) {
    native_handle_delete(handle);
  }

  return Void();
}

}  // namespace implementation
}  // namespace V4_0
}  // namespace allocator
}  // namespace display
}  // namespace hardware
}  // namespace qti
}  // namespace vendor
