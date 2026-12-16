#include <yaclib/exe/strand.hpp>
#include <yaclib/log.hpp>

namespace yaclib {

Strand::Strand(IExecutor& e) noexcept : Job{&detail::Unreachable, &OnDestroy}, _executor{e} {
}

Strand::~Strand() noexcept {
  YACLIB_DEBUG(_jobs.load(std::memory_order_relaxed) != Mark(), "Strand not empty in dtor");
}

IExecutor::Type Strand::Tag() const noexcept {
  return Type::Strand;
}

bool Strand::Alive() const noexcept {
  return _executor.Alive();
}

void Strand::Submit(Job& job) noexcept {
  auto* expected = _jobs.load(std::memory_order_relaxed);
  do {
    job.next = expected == Mark() ? nullptr : expected;
  } while (!_jobs.compare_exchange_weak(expected, &job, std::memory_order_acq_rel, std::memory_order_relaxed));
  if (expected == Mark()) {
    _executor.Submit(*this);
  }
}

void Strand::OnDestroy(Job* self) noexcept {
  if (self->Dropped()) {
    return OnDrop(self);
  }
  auto& strand = static_cast<Strand&>(*self);
  auto* node = strand._jobs.exchange(nullptr, std::memory_order_acquire);
  Node* prev = nullptr;
  do {
    auto* next = node->next;
    node->next = prev;
    prev = node;
    node = next;
  } while (node != nullptr);
  do {
    auto* next = prev->next;
    static_cast<Job*>(prev)->Call();
    prev = next;
  } while (prev != nullptr);
  if (strand._jobs.load(std::memory_order_relaxed) != node ||
      !strand._jobs.compare_exchange_strong(node, strand.Mark(), std::memory_order_release,
                                            std::memory_order_relaxed)) {
    strand._executor.Submit(strand);
  }
}

void Strand::OnDrop(Job* self) noexcept {
  auto& strand = static_cast<Strand&>(*self);
  auto* node = strand._jobs.exchange(strand.Mark(), std::memory_order_acq_rel);
  do {
    auto* next = node->next;
    static_cast<Job*>(node)->Drop();
    node = next;
  } while (node != nullptr);
}

detail::Node* Strand::Mark() noexcept {
  return static_cast<Node*>(this);
}

}  // namespace yaclib
