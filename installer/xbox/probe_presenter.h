#pragma once

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <winrt/Windows.UI.Core.h>

#include <array>

class ProbePresenter {
 public:
  explicit ProbePresenter(const winrt::Windows::UI::Core::CoreWindow& window);

  void Present(float red, float green, float blue);

 private:
  static constexpr UINT kBufferCount = 2;

  winrt::com_ptr<ID3D12Device> device_;
  winrt::com_ptr<ID3D12CommandQueue> queue_;
  winrt::com_ptr<IDXGISwapChain3> swap_chain_;
  winrt::com_ptr<ID3D12DescriptorHeap> rtv_heap_;
  std::array<winrt::com_ptr<ID3D12Resource>, kBufferCount> buffers_;
  std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kBufferCount> targets_{};
  winrt::com_ptr<ID3D12CommandAllocator> allocator_;
  winrt::com_ptr<ID3D12GraphicsCommandList> commands_;
  winrt::com_ptr<ID3D12Fence> fence_;
  winrt::handle fence_event_;
  UINT64 fence_value_ = 0;
};
