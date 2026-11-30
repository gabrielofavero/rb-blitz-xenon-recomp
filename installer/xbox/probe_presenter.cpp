#include "probe_presenter.h"

using winrt::check_hresult;
using winrt::com_ptr;

ProbePresenter::ProbePresenter(const winrt::Windows::UI::Core::CoreWindow& window) {
  check_hresult(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(device_.put())));

  D3D12_COMMAND_QUEUE_DESC queue_desc{};
  queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  check_hresult(device_->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(queue_.put())));

  com_ptr<IDXGIFactory2> factory;
  check_hresult(CreateDXGIFactory2(0, IID_PPV_ARGS(factory.put())));
  DXGI_SWAP_CHAIN_DESC1 swap_desc{};
  swap_desc.Width = 640;
  swap_desc.Height = 360;
  swap_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  swap_desc.SampleDesc.Count = 1;
  swap_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  swap_desc.BufferCount = kBufferCount;
  swap_desc.Scaling = DXGI_SCALING_STRETCH;
  swap_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  swap_desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
  com_ptr<IDXGISwapChain1> swap_chain;
  check_hresult(factory->CreateSwapChainForCoreWindow(
      queue_.get(), winrt::get_unknown(window), &swap_desc, nullptr, swap_chain.put()));
  swap_chain_ = swap_chain.as<IDXGISwapChain3>();

  D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
  heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  heap_desc.NumDescriptors = kBufferCount;
  check_hresult(device_->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(rtv_heap_.put())));
  const auto stride = device_->GetDescriptorHandleIncrementSize(heap_desc.Type);
  const auto start = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
  for (UINT i = 0; i < kBufferCount; ++i) {
    check_hresult(swap_chain_->GetBuffer(i, IID_PPV_ARGS(buffers_[i].put())));
    targets_[i].ptr = start.ptr + static_cast<SIZE_T>(i) * stride;
    device_->CreateRenderTargetView(buffers_[i].get(), nullptr, targets_[i]);
  }

  check_hresult(device_->CreateCommandAllocator(queue_desc.Type, IID_PPV_ARGS(allocator_.put())));
  check_hresult(device_->CreateCommandList(0, queue_desc.Type, allocator_.get(), nullptr,
                                           IID_PPV_ARGS(commands_.put())));
  check_hresult(commands_->Close());
  check_hresult(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.put())));
  fence_event_.attach(CreateEventExW(nullptr, nullptr, 0, EVENT_MODIFY_STATE | SYNCHRONIZE));
  if (!fence_event_) {
    winrt::throw_last_error();
  }
}

void ProbePresenter::Present(float red, float green, float blue) {
  check_hresult(allocator_->Reset());
  check_hresult(commands_->Reset(allocator_.get(), nullptr));

  const auto index = swap_chain_->GetCurrentBackBufferIndex();
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = buffers_[index].get();
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
  barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
  commands_->ResourceBarrier(1, &barrier);

  const float color[]{red, green, blue, 1.0f};
  commands_->ClearRenderTargetView(targets_[index], color, 0, nullptr);

  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
  barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
  commands_->ResourceBarrier(1, &barrier);
  check_hresult(commands_->Close());
  ID3D12CommandList* lists[]{commands_.get()};
  queue_->ExecuteCommandLists(1, lists);
  const auto present_result = swap_chain_->Present(1, 0);

  // A single allocator is sufficient because the probe waits after each frame.
  check_hresult(queue_->Signal(fence_.get(), ++fence_value_));
  check_hresult(fence_->SetEventOnCompletion(fence_value_, fence_event_.get()));
  const auto wait_result = WaitForSingleObjectEx(fence_event_.get(), 2000, FALSE);
  if (wait_result == WAIT_FAILED) {
    winrt::throw_last_error();
  }
  if (wait_result != WAIT_OBJECT_0) {
    winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
  }
  check_hresult(device_->GetDeviceRemovedReason());
  check_hresult(present_result);
}
