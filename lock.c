#include "os.h"

#define SPINLOCK_NO_OWNER ((reg_t)(~(reg_t)0U))

// 使用 AMO 尝试抢占锁字，返回交换前的旧值。
static inline uint32_t spin_try_acquire(volatile uint32_t *word) {
  uint32_t previous;
  uint32_t locked = 1U;

  asm volatile("amoswap.w.aq %0, %2, (%1)"
               : "=r"(previous)
               : "r"(word), "r"(locked)
               : "memory");
  return previous;
}

// 使用 release 语义把锁字恢复为未持有状态。
static inline void spin_release_word(volatile uint32_t *word) {
  uint32_t unlocked = 0U;

  asm volatile("amoswap.w.rl x0, %1, (%0)"
               :
               : "r"(word), "r"(unlocked)
               : "memory");
}

// 判断进入临界区前机器模式全局中断是否打开。
static inline uint32_t irq_was_enabled(reg_t status) {
  return (status & MSTATUS_MIE) != 0U;
}

// 判断当前 hart 是否已经持有这把锁。
static inline int spin_owned_by_current_hart(const struct spinlock *lock) {
  return lock->locked != 0U && lock->owner_hart == r_mhartid();
}

// 初始化自旋锁为未持有状态。
void spinlock_init(struct spinlock *lock) {
  if (lock == NULL) {
    panic("spinlock_init null");
  }

  lock->locked = 0U;
  lock->irq_enabled = 0U;
  lock->owner_hart = SPINLOCK_NO_OWNER;
}

// 关闭本地中断并获取自旋锁；递归加锁会触发 panic。
void spin_lock(struct spinlock *lock) {
  reg_t hart;
  reg_t status;

  if (lock == NULL) {
    panic("spin_lock null");
  }

  hart = r_mhartid();

  // 先关本地中断，避免持锁期间被抢占后在本地中断上下文里再次抢同一把锁。
  status = r_mstatus();
  w_mstatus(status & ~MSTATUS_MIE);

  if (spin_owned_by_current_hart(lock)) {
    panic("spin_lock recursive");
  }

  // amoswap.w.aq 提供 acquire 语义，确保临界区访问不会重排到抢锁之前。
  while (spin_try_acquire(&lock->locked) != 0U) {
  }

  lock->irq_enabled = irq_was_enabled(status);
  lock->owner_hart = hart;
}

// 释放自旋锁，并恢复加锁前的本地中断状态。
void spin_unlock(struct spinlock *lock) {
  reg_t hart;

  if (lock == NULL) {
    panic("spin_unlock null");
  }

  hart = r_mhartid();
  if (lock->locked == 0U || lock->owner_hart != hart) {
    panic("spin_unlock owner");
  }

  lock->owner_hart = SPINLOCK_NO_OWNER;

  // release 语义保证临界区写入先于解锁动作对外可见。
  spin_release_word(&lock->locked);

  if (lock->irq_enabled != 0U) {
    w_mstatus(r_mstatus() | MSTATUS_MIE);
  } else {
    w_mstatus(r_mstatus() & ~MSTATUS_MIE);
  }
}
