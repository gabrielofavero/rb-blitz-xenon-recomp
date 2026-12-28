// SPDX-License-Identifier: BSD-3-Clause
#include "rex_test.h"
#include "gpu/xenos/preparation_budget.h"

REX_TEST_CASE("Preparation pools leave CPU headroom and respect small workloads", "[gpu][preparation]") {
  using rex::gpu::PreparationWorkerCount;
  CHECK(PreparationWorkerCount(0,64)==0);
  CHECK(PreparationWorkerCount(1,64)==1);
  CHECK(PreparationWorkerCount(100,1)==1);
  CHECK(PreparationWorkerCount(100,2)==1);
  CHECK(PreparationWorkerCount(100,3)==1);
  CHECK(PreparationWorkerCount(100,4)==2);
  CHECK(PreparationWorkerCount(100,6)==4);
  CHECK(PreparationWorkerCount(100,64)==4);
}
