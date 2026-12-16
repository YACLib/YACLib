#pragma once

#include <yaclib/exe/executor.hpp>
#include <yaclib/exe/job.hpp>

#include <yaclib_std/atomic>

namespace yaclib {

/**
 * Strand is the asynchronous analogue of a mutex
 *
 * It guarantees that the tasks scheduled for it will be executed strictly sequentially.
 * Strand itself does not have its own threads, it decorates another executor and uses it to run its tasks.
 */
class Strand : private Job, public IExecutor {
 public:
  /**
   * \param e executor to decorate
   */
  explicit Strand(IExecutor& e) noexcept;

  ~Strand() noexcept override;

  [[nodiscard]] Type Tag() const noexcept final;

  [[nodiscard]] bool Alive() const noexcept final;

  void Submit(Job& job) noexcept final;

 private:
  static detail::Continuation OnRun(Resumable* self, Resumable* from);

  static void OnDrop(Job* self) noexcept;

  Node* Mark() noexcept;

  IExecutor& _executor;
  yaclib_std::atomic<Node*> _jobs{Mark()};
};

}  // namespace yaclib
