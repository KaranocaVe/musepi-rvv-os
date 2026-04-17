#include "os.h"

#define SPINLOCK_NO_OWNER ((reg_t)(~(reg_t)0U))

static inline uint32_t spin_try_acquire(volatile uint32_t *word) {
  uint32_t previous;
  uint32_t locked = 1U;

  asm volatile("amoswap.w.aq %0, %2, (%1)"
               : "=r"(previous)
               : "r"(word), "r"(locked)
               : "memory");
  return previous;
}

static inline void spin_release_word(volatile uint32_t *word) {
  uint32_t unlocked = 0U;

  asm volatile("amoswap.w.rl x0, %1, (%0)"
               :
               : "r"(word), "r"(unlocked)
               : "memory");
}

static inline uint32_t irq_was_enabled(reg_t status) {
  return (status & MSTATUS_MIE) != 0U;
}

static inline int spin_owned_by_current_hart(const struct spinlock *lock) {
  return lock->locked != 0U && lock->owner_hart == r_mhartid();
}

void spinlock_init(struct spinlock *lock) {
  if (lock == NULL) {
    panic("spinlock_init null");
  }

  lock->locked = 0U;
  lock->irq_enabled = 0U;
  lock->owner_hart = SPINLOCK_NO_OWNER;
}

void spin_lock(struct spinlock *lock) {
  reg_t hart;
  reg_t status;

  if (lock == NULL) {
    panic("spin_lock null");
  }

  hart = r_mhartid();

  /*
   * 第一步：先关本地中断，避免当前 hart 在持锁期间被抢占后，
   * 同一把锁再次在本地中断上下文里被获取而造成死锁。
   */
  status = r_mstatus();
  w_mstatus(status & ~MSTATUS_MIE);

  if (spin_owned_by_current_hart(lock)) {
    panic("spin_lock recursive");
  }

  /*
   * 第二步：用 AMO 自旋争抢共享锁。
   * amoswap.w.aq 提供 acquire 语义，确保后续临界区访问
   * 不会被重排到抢锁动作之前。
   */
  while (spin_try_acquire(&lock->locked) != 0U) {
  }

  lock->irq_enabled = irq_was_enabled(status);
  lock->owner_hart = hart;
}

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

  /*
   * 用 release 语义释放锁，保证临界区内的写入先于解锁动作对外可见。
   */
  spin_release_word(&lock->locked);

  if (lock->irq_enabled != 0U) {
    w_mstatus(r_mstatus() | MSTATUS_MIE);
  } else {
    w_mstatus(r_mstatus() & ~MSTATUS_MIE);
  }
}
