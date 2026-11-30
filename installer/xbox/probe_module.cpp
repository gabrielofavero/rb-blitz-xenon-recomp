#include <cstdint>

extern "C" __declspec(dllexport) std::uint32_t RbBlitzProbeModuleAbi() noexcept {
  return 1;
}
