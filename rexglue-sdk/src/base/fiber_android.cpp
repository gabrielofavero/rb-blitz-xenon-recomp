#include <rex/platform/thread.h>

#include <cassert>
#include <cstdlib>
#include <memory>

// Bionic exposes signal contexts but has no getcontext/makecontext/swapcontext.
// Preserve the native ABI's callee-saved registers, stack and floating point controls.
extern "C" void rex_android_switch_fiber(rex::u64* from, const rex::u64* to);

#if REX_ARCH_AMD64
asm(R"(
    .text
    .p2align 4
    .globl rex_android_switch_fiber
    .hidden rex_android_switch_fiber
    .type rex_android_switch_fiber,@function
rex_android_switch_fiber:
    lea 8(%rsp), %rax
    mov %rax, 0(%rdi)
    mov 0(%rsp), %rax
    mov %rax, 8(%rdi)
    mov %rbx, 16(%rdi)
    mov %rbp, 24(%rdi)
    mov %r12, 32(%rdi)
    mov %r13, 40(%rdi)
    mov %r14, 48(%rdi)
    mov %r15, 56(%rdi)
    stmxcsr 64(%rdi)
    fnstcw 68(%rdi)
    mov 16(%rsi), %rbx
    mov 24(%rsi), %rbp
    mov 32(%rsi), %r12
    mov 40(%rsi), %r13
    mov 48(%rsi), %r14
    mov 56(%rsi), %r15
    ldmxcsr 64(%rsi)
    fldcw 68(%rsi)
    mov 0(%rsi), %rsp
    jmp *8(%rsi)
    .size rex_android_switch_fiber, .-rex_android_switch_fiber
)");
#elif REX_ARCH_ARM64
asm(R"(
    .text
    .p2align 2
    .globl rex_android_switch_fiber
    .hidden rex_android_switch_fiber
    .type rex_android_switch_fiber,%function
rex_android_switch_fiber:
    mov x2, sp
    stp x2, x30, [x0, #0]
    stp x19, x20, [x0, #16]
    stp x21, x22, [x0, #32]
    stp x23, x24, [x0, #48]
    stp x25, x26, [x0, #64]
    stp x27, x28, [x0, #80]
    str x29, [x0, #96]
    stp d8, d9, [x0, #104]
    stp d10, d11, [x0, #120]
    stp d12, d13, [x0, #136]
    stp d14, d15, [x0, #152]
    mrs x2, fpcr
    str x2, [x0, #168]
    ldp x19, x20, [x1, #16]
    ldp x21, x22, [x1, #32]
    ldp x23, x24, [x1, #48]
    ldp x25, x26, [x1, #64]
    ldp x27, x28, [x1, #80]
    ldr x29, [x1, #96]
    ldp d8, d9, [x1, #104]
    ldp d10, d11, [x1, #120]
    ldp d12, d13, [x1, #136]
    ldp d14, d15, [x1, #152]
    ldr x2, [x1, #168]
    msr fpcr, x2
    ldp x2, x30, [x1, #0]
    mov sp, x2
    ret
    .size rex_android_switch_fiber, .-rex_android_switch_fiber
)");
#endif

namespace rex::platform {
namespace {
thread_local Fiber* g_current_fiber = nullptr;
}  // namespace

Fiber* Fiber::GetCurrent() {
  return g_current_fiber;
}

Fiber* Fiber::ConvertCurrentThread() {
  auto fiber = std::make_unique<Fiber>();
  fiber->is_thread_fiber_ = true;
  g_current_fiber = fiber.get();
  return fiber.release();
}

Fiber* Fiber::Create(size_t stack_size, void (*entry)(void*), void* arg) {
  if (stack_size < 32 || !entry) {
    return nullptr;
  }
  auto fiber = std::make_unique<Fiber>();
  fiber->entry_ = entry;
  fiber->arg_ = arg;
  fiber->stack_.resize(stack_size);
  auto stack = reinterpret_cast<uintptr_t>(fiber->stack_.data() + fiber->stack_.size()) & ~uintptr_t{15};
#if REX_ARCH_AMD64
  // A SysV function enters with a return slot already on the aligned stack.
  stack -= sizeof(uintptr_t);
  *reinterpret_cast<uintptr_t*>(stack) = 0;
  u32 mxcsr = 0;
  u16 x87_control = 0;
  asm volatile("stmxcsr %0" : "=m"(mxcsr));
  asm volatile("fnstcw %0" : "=m"(x87_control));
  fiber->context_[8] = (static_cast<u64>(x87_control) << 32) | mxcsr;
#elif REX_ARCH_ARM64
  asm volatile("mrs %0, fpcr" : "=r"(fiber->context_[21]));
#endif
  fiber->context_[0] = stack;
  fiber->context_[1] = reinterpret_cast<uintptr_t>(&Fiber::Trampoline);
  return fiber.release();
}

void Fiber::Trampoline() {
  Fiber* fiber = g_current_fiber;
  fiber->entry_(fiber->arg_);
  std::abort();
}

void Fiber::SwitchTo(Fiber* target) {
  Fiber* from = g_current_fiber;
  g_current_fiber = target;
  rex_android_switch_fiber(from->context_.data(), target->context_.data());
}

void Fiber::Destroy() {
  if (is_thread_fiber_) {
    g_current_fiber = nullptr;
  } else {
    assert(this != g_current_fiber && "Destroy called on the currently running fiber");
  }
  delete this;
}

}  // namespace rex::platform
