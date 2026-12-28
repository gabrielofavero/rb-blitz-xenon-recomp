/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <rex/logging/log_category.h>
#include <rex/math.h>
#include "gpu/xenos/host/d3d12/d3d12_upload_buffer_pool.h"
#include "gpu/xenos/host/d3d12/d3d12_objects.h"

namespace rex::gpu::d3d12 {

D3D12UploadBufferPool::D3D12UploadBufferPool(const D3D12Provider& provider, size_t page_size)
    : GraphicsUploadBufferPool(rex::RoundUpPow2(
          page_size, static_cast<size_t>(D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT))),
      provider_(provider) {}

u8* D3D12UploadBufferPool::Request(u64 submission_index, size_t size, size_t alignment,
                                        ID3D12Resource** buffer_out, size_t* offset_out,
                                        D3D12_GPU_VIRTUAL_ADDRESS* gpu_address_out) {
  if (size > page_size_) {
    // The callers of Request need their data to be contiguous, so make the
    // request fit a single page by increasing the page size, as the pages that
    // have already been allocated keep the size they were created with (so this
    // doesn't affect the ones that may still be in use). For example, the
    // texture cache stages converted guest texture data, the size of which
    // depends on the size of the texture.
    page_size_ = rex::RoundUpPow2(size, size_t(D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT));
  }
  size_t offset;
  const D3D12Page* page = static_cast<const D3D12Page*>(
      GraphicsUploadBufferPool::Request(submission_index, size, alignment, offset));
  if (!page) {
    return nullptr;
  }
  if (buffer_out) {
    *buffer_out = page->buffer.Get();
  }
  if (offset_out) {
    *offset_out = offset;
  }
  if (gpu_address_out) {
    *gpu_address_out = page->gpu_address + offset;
  }
  return reinterpret_cast<u8*>(page->mapping) + offset;
}

u8* D3D12UploadBufferPool::RequestPartial(u64 submission_index, size_t size, size_t alignment,
                                          ID3D12Resource** buffer_out, size_t* offset_out,
                                          size_t* size_out,
                                          D3D12_GPU_VIRTUAL_ADDRESS* gpu_address_out) {
  size_t offset, size_obtained;
  const D3D12Page* page = static_cast<const D3D12Page*>(GraphicsUploadBufferPool::RequestPartial(
      submission_index, size, alignment, offset, size_obtained));
  if (!page) {
    return nullptr;
  }
  if (buffer_out) {
    *buffer_out = page->buffer.Get();
  }
  if (offset_out) {
    *offset_out = offset;
  }
  if (size_out) {
    *size_out = size_obtained;
  }
  if (gpu_address_out) {
    *gpu_address_out = page->gpu_address + offset;
  }
  return reinterpret_cast<u8*>(page->mapping) + offset;
}

std::unique_ptr<GraphicsUploadBufferPool::Page> D3D12UploadBufferPool::CreatePageImplementation() {
  D3D12_RESOURCE_DESC buffer_desc;
  objects::FillBufferResourceDesc(buffer_desc, page_size_, D3D12_RESOURCE_FLAG_NONE);
  Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
  ID3D12Device* device = provider_.GetDevice();
  const D3D12_HEAP_FLAGS heap_flags = provider_.GetHeapFlagCreateNotZeroed();
#if REX_PLATFORM_XBOX_UWP
  const bool trace_allocation = provider_.GetSettings().device_lost_diagnostics.Get();
  const HRESULT status_before = trace_allocation ? device->GetDeviceRemovedReason() : S_OK;
#endif
  const HRESULT result = device->CreateCommittedResource(
      &objects::kHeapPropertiesUpload, heap_flags, &buffer_desc, D3D12_RESOURCE_STATE_GENERIC_READ,
      nullptr, IID_PPV_ARGS(&buffer));
  if (FAILED(result)) {
#if REX_PLATFORM_XBOX_UWP
    if (trace_allocation) {
      REXUI_ERROR("gpu_fault: upload allocation bytes={} heap flags=0x{:08X} "
                  "HRESULT=0x{:08X} device status before=0x{:08X} after=0x{:08X}",
                  page_size_, static_cast<u32>(heap_flags), static_cast<u32>(result),
                  static_cast<u32>(status_before), static_cast<u32>(device->GetDeviceRemovedReason()));
    }
#endif
    REXUI_FAIL(nullptr, "Failed to create a D3D upload buffer with {} bytes (HRESULT=0x{:08X})",
               page_size_, static_cast<u32>(result));
  }
  D3D12_RANGE read_range;
  read_range.Begin = 0;
  read_range.End = 0;
  void* mapping;
  if (FAILED(buffer->Map(0, &read_range, &mapping))) {
    REXUI_ERROR("Failed to map a D3D upload buffer with {} bytes", page_size_);
    buffer->Release();
    return nullptr;
  }
  return std::make_unique<D3D12Page>(buffer.Get(), mapping);
}

D3D12UploadBufferPool::D3D12Page::D3D12Page(ID3D12Resource* buffer, void* mapping)
    : buffer(buffer), mapping(mapping) {
  gpu_address = buffer->GetGPUVirtualAddress();
}

}  // namespace rex::gpu::d3d12
