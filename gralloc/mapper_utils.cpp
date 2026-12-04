/*
 * Copyright 2022 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * Changes from Qualcomm Innovation Center are provided under the following license:
 * Copyright (c) 2023 Qualcomm Innovation Center, Inc. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause-Clear
 */

#include "gr_snap_helper.h"
#include "gr_utils.h"
#include "mapper_utils.h"

namespace mapper {

gralloc::GrallocSnapHelper *snap_helper_ = nullptr;

AIMapper_Error LazyInit() {
  if (snap_helper_ == nullptr) {
    snap_helper_ = gralloc::GrallocSnapHelper::GetInstance();
    if (snap_helper_ == nullptr) {
      ALOGW("Unable to get snap helper");
      return AIMAPPER_ERROR_NO_RESOURCES;
    }
  }
  return AIMAPPER_ERROR_NONE;
}

/*
 * Without SnapAlloc (Kalama) buffers keep the private_handle_t and the gralloc4 metadata region,
 * and QtiMapper5Legacy answers the SnapAlloc metadata queries from them. Report the state the
 * way SnapMetadataManager::GetMetadataState() does: types SnapAlloc cannot set are always
 * present, settable types are present once set. Only the types the legacy mapper answers are
 * reported; the state of a settable type comes from the set flags of the metadata region, which
 * the importing mapper has mapped. Everything else stays UNSUPPORTED.
 */
#define ASSERT_SAME_TYPE(snap, qti) \
  static_assert(static_cast<int64_t>(SnapMetadataType::snap) == (qti), #snap " differs from " #qti)
ASSERT_SAME_TYPE(VT_TIMESTAMP, QTI_VT_TIMESTAMP);
ASSERT_SAME_TYPE(PP_PARAM_INTERLACED, QTI_PP_PARAM_INTERLACED);
ASSERT_SAME_TYPE(VIDEO_PERF_MODE, QTI_VIDEO_PERF_MODE);
ASSERT_SAME_TYPE(GRAPHICS_METADATA, QTI_GRAPHICS_METADATA);
ASSERT_SAME_TYPE(REFRESH_RATE, QTI_REFRESH_RATE);
ASSERT_SAME_TYPE(MAP_SECURE_BUFFER, QTI_MAP_SECURE_BUFFER);
ASSERT_SAME_TYPE(LINEAR_FORMAT, QTI_LINEAR_FORMAT);
ASSERT_SAME_TYPE(SINGLE_BUFFER_MODE, QTI_SINGLE_BUFFER_MODE);
ASSERT_SAME_TYPE(CROP, static_cast<int64_t>(
                           aidl::android::hardware::graphics::common::StandardMetadataType::CROP));
ASSERT_SAME_TYPE(DATASPACE, static_cast<int64_t>(
                                aidl::android::hardware::graphics::common::StandardMetadataType::DATASPACE));
ASSERT_SAME_TYPE(BLEND_MODE, static_cast<int64_t>(
                                 aidl::android::hardware::graphics::common::StandardMetadataType::BLEND_MODE));
#undef ASSERT_SAME_TYPE

static AIMapper_Error GetLegacyMetadataState(buffer_handle_t buffer_handle,
                                             SnapMetadataType metadata_type, bool *out) {
  if (!out) {
    return AIMAPPER_ERROR_BAD_VALUE;
  }
  if (private_handle_t::validate(buffer_handle)) {
    return AIMAPPER_ERROR_BAD_BUFFER;
  }
  auto hnd = static_cast<const private_handle_t *>(buffer_handle);

  switch (metadata_type) {
    case SnapMetadataType::BUFFER_ID:
    case SnapMetadataType::USAGE:
    case SnapMetadataType::ALLOCATION_SIZE:
    case SnapMetadataType::LAYER_COUNT:
    case SnapMetadataType::COMPRESSION:
    case SnapMetadataType::PLANE_LAYOUTS:
    case SnapMetadataType::FD:
    case SnapMetadataType::ALIGNED_WIDTH_IN_PIXELS:
    case SnapMetadataType::STRIDE:
    case SnapMetadataType::ALIGNED_HEIGHT_IN_PIXELS:
    case SnapMetadataType::BUFFER_TYPE:
    case SnapMetadataType::CUSTOM_DIMENSIONS_STRIDE:
    case SnapMetadataType::CUSTOM_DIMENSIONS_HEIGHT:
    case SnapMetadataType::RGB_DATA_ADDRESS:
    case SnapMetadataType::BASE_ADDRESS:
    case SnapMetadataType::IS_UBWC:
    case SnapMetadataType::IS_TILE_RENDERED:
    case SnapMetadataType::IS_CACHED:
    case SnapMetadataType::PIXEL_FORMAT_ALLOCATED:
      *out = true;
      return AIMAPPER_ERROR_NONE;
    case SnapMetadataType::DATASPACE: {
      // getGralloc4Array() treats DATASPACE as always set, but the gralloc4 back-end reports
      // UNKNOWN until it has been set; QtiMapper5Legacy answers it only then as well.
      if (!hnd->base_metadata) {
        return AIMAPPER_ERROR_UNSUPPORTED;
      }
      auto metadata = reinterpret_cast<MetaData_t *>(hnd->base_metadata);
      *out = metadata->isStandardMetadataSet[GET_STANDARD_METADATA_STATUS_INDEX(
          static_cast<int64_t>(SnapMetadataType::DATASPACE))];
      return AIMAPPER_ERROR_NONE;
    }
    case SnapMetadataType::CROP:
    case SnapMetadataType::BLEND_MODE:
    case SnapMetadataType::VT_TIMESTAMP:
    case SnapMetadataType::PP_PARAM_INTERLACED:
    case SnapMetadataType::VIDEO_PERF_MODE:
    case SnapMetadataType::GRAPHICS_METADATA:
    case SnapMetadataType::REFRESH_RATE:
    case SnapMetadataType::MAP_SECURE_BUFFER:
    case SnapMetadataType::LINEAR_FORMAT:
    case SnapMetadataType::SINGLE_BUFFER_MODE: {
      // These SnapAlloc types have the values of the standard and QTI_* gralloc4 types.
      if (!hnd->base_metadata) {
        return AIMAPPER_ERROR_UNSUPPORTED;
      }
      *out = gralloc::getGralloc4Array(reinterpret_cast<MetaData_t *>(hnd->base_metadata),
                                       static_cast<int64_t>(metadata_type));
      return AIMAPPER_ERROR_NONE;
    }
    default:
      return AIMAPPER_ERROR_UNSUPPORTED;
  }
}

AIMapper_Error GetMetadataState(buffer_handle_t buffer_handle, SnapMetadataType metadata_type,
                                bool *out) {
  AIMapper_Error error = LazyInit();
  if (error == AIMAPPER_ERROR_NONE) {
    if (buffer_handle != nullptr && !snap_helper_->IsSnapAllocEnabled()) {
      return GetLegacyMetadataState(buffer_handle, metadata_type, out);
    }
    return (static_cast<AIMapper_Error>(snap_helper_->GetMetadataState(
        const_cast<native_handle_t *>(buffer_handle), metadata_type, out)));
  }
  return error;
}

gralloc::BufferDescriptor ConvertAidlToGrallocDescriptor(const BufferDescriptorInfo &info) {
  gralloc::BufferDescriptor desc;

  desc.SetName(std::string(reinterpret_cast<const char *>(info.name.data())));
  desc.SetDimensions(static_cast<int>(info.width), static_cast<int>(info.height));
  desc.SetLayerCount(static_cast<uint32_t>(info.layerCount));
  desc.SetColorFormat(static_cast<int>(info.format));
  desc.SetUsage(static_cast<uint64_t>(info.usage));
  desc.SetReservedSize(static_cast<uint64_t>(info.reservedSize));

  return desc;
}

BufferDescriptorInfo ConvertGrallocToAidlDescriptor(const gralloc::BufferDescriptor &info) {
  BufferDescriptorInfo desc{
      .width = info.GetWidth(),
      .height = info.GetHeight(),
      .layerCount = static_cast<int>(info.GetLayerCount()),
      .format = static_cast<GrallocPixelFormat>(info.GetFormat()),
      .usage = static_cast<GrallocBufferUsage>(info.GetUsage()),
      .reservedSize = static_cast<int64_t>(info.GetReservedSize()),
  };
  auto nameLength = std::min(info.GetName().size(), desc.name.size() - 1);
  memcpy(desc.name.data(), info.GetName().data(), nameLength);

  return desc;
}

AIMapper_Error GetFromBufferDescriptor(BufferDescriptorInfo aidl_desc,
                                       SnapMetadataType metadata_type, void *out,
                                       bool convert_to_hidl_bytestream) {
  AIMapper_Error error = LazyInit();
  if (error == AIMAPPER_ERROR_NONE) {
    if (!snap_helper_->IsSnapAllocEnabled()) {
      return AIMAPPER_ERROR_UNSUPPORTED;
    }
    return (static_cast<AIMapper_Error>(snap_helper_->GetFromBufferDescriptor(
        ConvertAidlToGrallocDescriptor(aidl_desc), static_cast<uint64_t>(metadata_type), out,
        convert_to_hidl_bytestream)));
  }
  return error;
}

}  // namespace mapper