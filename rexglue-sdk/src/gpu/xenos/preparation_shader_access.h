// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <mutex>
#include "gpu/xenos/pipeline/shader/shader.h"

namespace rex::gpu {
// A live draw skips busy preparation shaders instead of waiting on a translation.
// Ordinary draws keep their existing path once the preparation workers have joined.
class PreparationShaderAccess {
 public:
  PreparationShaderAccess()=default;
  PreparationShaderAccess(bool active,Shader* vertex,Shader* pixel) {
    if(!active) return;
    if(vertex) {
      vertex_=std::unique_lock<std::recursive_mutex>(vertex->GetPreparationMutex(),std::try_to_lock);
      if(!vertex_.owns_lock()) { allowed_=false; return; }
    }
    if(pixel && pixel!=vertex) {
      pixel_=std::unique_lock<std::recursive_mutex>(pixel->GetPreparationMutex(),std::try_to_lock);
      if(!pixel_.owns_lock()) {
        if(vertex_.owns_lock()) vertex_.unlock();
        allowed_=false;
      }
    }
  }
  PreparationShaderAccess(PreparationShaderAccess&&)=default;
  PreparationShaderAccess& operator=(PreparationShaderAccess&&)=default;
  explicit operator bool() const { return allowed_; }
 private:
  bool allowed_=true;
  std::unique_lock<std::recursive_mutex> vertex_,pixel_;
};
}
