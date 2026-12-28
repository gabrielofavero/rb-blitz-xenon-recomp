// SPDX-License-Identifier: BSD-3-Clause
#include "rex_test.h"
#include <array>
#include <future>
#include <thread>
#include "gpu/xenos/preparation_shader_access.h"

REX_TEST_CASE("Draw access does not wait for a busy preparation shader", "[gpu][preparation]") {
  constexpr std::array<rex::u32,2> ucode{0,0};
  rex::gpu::Shader vertex(rex::xenos::ShaderType::kVertex,1,ucode.data(),ucode.size());
  rex::gpu::Shader pixel(rex::xenos::ShaderType::kPixel,2,ucode.data(),ucode.size());
  std::promise<void> started,release;
  auto gate=release.get_future();
  std::thread worker([&] {
    std::unique_lock lock(pixel.GetPreparationMutex());
    started.set_value();
    gate.wait();
  });
  started.get_future().wait();
  auto draw=std::async(std::launch::async,[&] {
    return bool(rex::gpu::PreparationShaderAccess(true,&vertex,&pixel));
  });
  const bool returned=draw.wait_for(std::chrono::seconds(2))==std::future_status::ready;
  bool allowed=true;
  if(returned) allowed=draw.get();
  release.set_value();
  worker.join();
  if(!returned) allowed=draw.get();
  CHECK(returned);
  CHECK_FALSE(allowed);
  // A refused draw released its first shader and left the next draw usable.
  CHECK(bool(rex::gpu::PreparationShaderAccess(true,&vertex,&pixel)));
}

REX_TEST_CASE("Preparation access permits nested use and the completed fast path", "[gpu][preparation]") {
  constexpr std::array<rex::u32,2> ucode{0,0};
  rex::gpu::Shader shader(rex::xenos::ShaderType::kVertex,1,ucode.data(),ucode.size());
  std::unique_lock owner(shader.GetPreparationMutex());
  CHECK(bool(rex::gpu::PreparationShaderAccess(true,&shader,&shader)));
  CHECK(bool(rex::gpu::PreparationShaderAccess(false,&shader,nullptr)));
}
