#pragma once

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/types.h>
#include "gpu/xenos/host/d3d12/d3d12_api.h"

namespace rex::gpu::d3d12 {

// Opt-in diagnostics shared by the presenter and guest command processor. All
// interface failures are recorded: a console may expose only part of DRED.
class D3D12DeviceDiagnostics {
 public:
  static void PrepareDevice(PFN_D3D12_GET_DEBUG_INTERFACE get_debug_interface, bool validation) {
    Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedDataSettings> dred;
    HRESULT result = get_debug_interface(IID_PPV_ARGS(&dred));
    REXGPU_INFO("gpu_fault: DRED settings HRESULT=0x{:08X}", static_cast<u32>(result));
    if (SUCCEEDED(result)) {
      dred->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
      dred->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
      REXGPU_INFO("gpu_fault: requested breadcrumbs and page-fault tracking before device creation");
    }
    if (!validation) {
      REXGPU_INFO("gpu_fault: CPU validation disabled; DRED tracking remains requested");
      return;
    }
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    result = get_debug_interface(IID_PPV_ARGS(&debug));
    REXGPU_INFO("gpu_fault: debug layer interface HRESULT=0x{:08X}", static_cast<u32>(result));
    if (SUCCEEDED(result)) {
      debug->EnableDebugLayer();
      REXGPU_INFO("gpu_fault: CPU validation enabled; GPU-based validation not requested");
    }
  }

  explicit D3D12DeviceDiagnostics(ID3D12Device* device) : device_(device) {
    HRESULT result = device->QueryInterface(IID_PPV_ARGS(&info_queue_));
    REXGPU_INFO("gpu_fault: info queue HRESULT=0x{:08X}", static_cast<u32>(result));
    if (info_queue_) {
      info_queue_->SetMessageCountLimit(4096);
      // Retain messages hidden by the renderer's normal warning filter.
      info_queue_->ClearStorageFilter();
      result = info_queue_.As(&callback_queue_);
      if (SUCCEEDED(result)) {
        result = callback_queue_->RegisterMessageCallback(
            &MessageCallback, D3D12_MESSAGE_CALLBACK_FLAG_NONE, this, &callback_cookie_);
        callback_registered_ = SUCCEEDED(result);
      }
      REXGPU_INFO("gpu_fault: validation callback HRESULT=0x{:08X}", static_cast<u32>(result));
    }
    Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedData> dred;
    result = device->QueryInterface(IID_PPV_ARGS(&dred));
    REXGPU_INFO("gpu_fault: device DRED interface HRESULT=0x{:08X}", static_cast<u32>(result));
  }

  ~D3D12DeviceDiagnostics() {
    if (callback_registered_) callback_queue_->UnregisterMessageCallback(callback_cookie_);
  }

  void DrainMessages() {
    if (!info_queue_ || callback_registered_) return;
    std::lock_guard lock(messages_mutex_);
    const UINT64 count = info_queue_->GetNumStoredMessagesAllowedByRetrievalFilter();
    for (UINT64 i = 0; i < count && i < 4096; ++i) {
      SIZE_T size = 0;
      if (FAILED(info_queue_->GetMessage(i, nullptr, &size)) || !size || size > 1024 * 1024) continue;
      std::vector<unsigned char> storage(size);
      auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
      if (SUCCEEDED(info_queue_->GetMessage(i, message, &size))) {
        MessageCallback(message->Category, message->Severity, message->ID,
                        message->pDescription, this);
      }
    }
    info_queue_->ClearStoredMessages();
  }

  void Report(HRESULT reason) {
    // Competing UI/GPU failures must finish reporting before either aborts.
    std::lock_guard lock(report_mutex_);
    DrainMessages();
    REXGPU_ERROR("gpu_fault: device removed reason=0x{:08X}", static_cast<u32>(reason));
    Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedData> dred;
    HRESULT result = device_->QueryInterface(IID_PPV_ARGS(&dred));
    if (FAILED(result)) {
      REXGPU_ERROR("gpu_fault: no DRED interface HRESULT=0x{:08X}", static_cast<u32>(result));
      return;
    }
    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT breadcrumbs{};
    result = dred->GetAutoBreadcrumbsOutput(&breadcrumbs);
    REXGPU_ERROR("gpu_fault: breadcrumbs HRESULT=0x{:08X}", static_cast<u32>(result));
    if (SUCCEEDED(result)) {
      const auto* node = breadcrumbs.pHeadAutoBreadcrumbNode;
      for (u32 index = 0; node && index < 128; ++index, node = node->pNext) {
        const u32 completed = node->pLastBreadcrumbValue
                                  ? std::min(*node->pLastBreadcrumbValue, node->BreadcrumbCount) : 0;
        REXGPU_ERROR("gpu_fault: node={} list='{}' queue='{}' completed={}/{} progress_available={}",
                     index, Name(node->pCommandListDebugNameA, node->pCommandListDebugNameW),
                     Name(node->pCommandQueueDebugNameA, node->pCommandQueueDebugNameW),
                     completed, node->BreadcrumbCount, node->pLastBreadcrumbValue != nullptr);
        if (!node->pCommandHistory) continue;
        const u32 begin = completed > 8 ? completed - 8 : 0;
        const u32 end = completed + std::min(8u, node->BreadcrumbCount - completed);
        for (u32 i = begin; i < end; ++i) {
          REXGPU_ERROR("gpu_fault: op[{}]={} {}", i,
                       static_cast<u32>(node->pCommandHistory[i]),
                       i < completed ? "completed" : "not confirmed complete");
        }
      }
      if (!breadcrumbs.pHeadAutoBreadcrumbNode) REXGPU_ERROR("gpu_fault: no breadcrumb nodes");
    }
    D3D12_DRED_PAGE_FAULT_OUTPUT page_fault{};
    result = dred->GetPageFaultAllocationOutput(&page_fault);
    REXGPU_ERROR("gpu_fault: page fault HRESULT=0x{:08X} VA=0x{:016X}",
                 static_cast<u32>(result), page_fault.PageFaultVA);
    if (SUCCEEDED(result)) {
      LogAllocations("existing", page_fault.pHeadExistingAllocationNode);
      LogAllocations("recently freed", page_fault.pHeadRecentFreedAllocationNode);
    }
    REXGPU_ERROR("gpu_fault: end device-removal diagnostics");
  }

 private:
  static std::string Name(const char* narrow, const wchar_t* wide) {
    if (narrow) return narrow;
    if (!wide) return "<unnamed>";
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 0) return "<name unavailable>";
    std::string name(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, name.data(), size, nullptr, nullptr);
    name.pop_back();
    return name;
  }

  static void LogAllocations(const char* kind, const D3D12_DRED_ALLOCATION_NODE* node) {
    for (u32 i = 0; node && i < 128; ++i, node = node->pNext) {
      REXGPU_ERROR("gpu_fault: {} allocation type={} name='{}'", kind,
                   static_cast<u32>(node->AllocationType), Name(node->ObjectNameA, node->ObjectNameW));
    }
  }

  static void CALLBACK MessageCallback(D3D12_MESSAGE_CATEGORY category,
      D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id, LPCSTR description, void* context) {
    if (severity > D3D12_MESSAGE_SEVERITY_WARNING) return;
    auto* self = static_cast<D3D12DeviceDiagnostics*>(context);
    const u32 count = self->message_count_.fetch_add(1, std::memory_order_relaxed);
    if (count < 512) {
      REXGPU_ERROR("gpu_validation: severity={} category={} id={} {}",
                   static_cast<u32>(severity), static_cast<u32>(category),
                   static_cast<u32>(id), description ? description : "<no description>");
    } else if (count == 512) {
      REXGPU_ERROR("gpu_validation: message log capped at 512 warnings/errors");
    }
  }

  ID3D12Device* device_;
  Microsoft::WRL::ComPtr<ID3D12InfoQueue> info_queue_;
  Microsoft::WRL::ComPtr<ID3D12InfoQueue1> callback_queue_;
  DWORD callback_cookie_ = 0;
  bool callback_registered_ = false;
  std::atomic<u32> message_count_{0};
  std::mutex report_mutex_;
  std::mutex messages_mutex_;
};

}  // namespace rex::gpu::d3d12
