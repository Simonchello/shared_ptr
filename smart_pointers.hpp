#include <concepts>
#include <memory>

template <typename T>
class SharedPtr;
template <typename T>
class WeakPtr;

namespace detail {

struct BaseControlBlock {
  std::size_t shared_count_data;
  std::size_t weak_count_data;

  BaseControlBlock(std::size_t initial_shared_count,
                   std::size_t initial_weak_count)
      : shared_count_data(initial_shared_count),
        weak_count_data(initial_weak_count) {}
  virtual ~BaseControlBlock() = default;

  virtual void dispose_object() = 0;
  virtual void destroy_self() = 0;
  virtual void* get_ptr() const = 0;

  void increment_shared() { ++shared_count_data; }
  void decrement_shared();
  void increment_weak() { ++weak_count_data; }
  void decrement_weak();
};

void BaseControlBlock::decrement_shared() {
  if (--shared_count_data == 0) {
    dispose_object();
    if (weak_count_data == 0) {
      destroy_self();
    }
  }
}

void BaseControlBlock::decrement_weak() {
  if (--weak_count_data == 0 && shared_count_data == 0) {
    destroy_self();
  }
}

template <typename PtrT, typename Deleter, typename Allocator>
struct PtrControlBlock : public BaseControlBlock {
  PtrT* actual_ptr_data;
  [[no_unique_address]] Deleter deleter_data;
  [[no_unique_address]] Allocator cb_allocator_data;

  PtrControlBlock(PtrT* ptr_val, Deleter deleter_val,
                  Allocator allocator_instance)
      : BaseControlBlock(1, 0),
        actual_ptr_data(ptr_val),
        deleter_data(std::move(deleter_val)),
        cb_allocator_data(std::move(allocator_instance)) {}

  void dispose_object() override;

  void destroy_self() override;

  void* get_ptr() const override { return static_cast<void*>(actual_ptr_data); }
};

template <typename PtrT, typename Deleter, typename Allocator>
void PtrControlBlock<PtrT, Deleter, Allocator>::destroy_self() {
  using ActualCBAllocator =
      typename std::allocator_traits<Allocator>::template rebind_alloc<
          PtrControlBlock<PtrT, Deleter, Allocator>>;
  ActualCBAllocator alloc(cb_allocator_data);

  ActualCBAllocator temp_alloc = alloc;
  std::allocator_traits<ActualCBAllocator>::destroy(temp_alloc, this);
  temp_alloc.deallocate(this, 1);
}

template <typename PtrT, typename Deleter, typename Allocator>
void PtrControlBlock<PtrT, Deleter, Allocator>::dispose_object() {
  if (actual_ptr_data) {
    deleter_data(actual_ptr_data);
    actual_ptr_data = nullptr;
  }
}

template <typename T, typename Allocator>
struct InPlaceControlBlock : public BaseControlBlock {
  Allocator object_allocator;
  alignas(alignof(T)) std::byte object_storage[sizeof(T)];

  template <typename... Args>
  InPlaceControlBlock(Allocator alloc_val, Args&&... object_args)
      : BaseControlBlock(1, 0), object_allocator(std::move(alloc_val)) {
    std::allocator_traits<Allocator>::construct(
        object_allocator, get_object_ptr(), std::forward<Args>(object_args)...);
  }

  T* get_object_ptr() {
    return reinterpret_cast<T*>(std::addressof(object_storage));
  }

  const T* get_object_ptr() const {
    return reinterpret_cast<const T*>(std::addressof(object_storage));
  }

  void dispose_object() override {
    std::allocator_traits<Allocator>::destroy(object_allocator,
                                              get_object_ptr());
  }

  void destroy_self() override;

  void* get_ptr() const override { return const_cast<T*>(get_object_ptr()); }
};

template <typename T, typename Allocator>
void InPlaceControlBlock<T, Allocator>::destroy_self() {
  using ActualCBAllocator = typename std::allocator_traits<
      Allocator>::template rebind_alloc<InPlaceControlBlock<T, Allocator>>;
  ActualCBAllocator alloc(object_allocator);
  ActualCBAllocator temp_alloc = alloc;
  temp_alloc.deallocate(this, 1);
}

}  // namespace detail

template <typename T>
class SharedPtr {
 public:
  using ElementType = T;
  using WeakType = WeakPtr<T>;

 private:
  ElementType* stored_ptr_ = nullptr;
  detail::BaseControlBlock* cb_ = nullptr;

  template <typename U>
  friend class SharedPtr;
  template <typename U>
  friend class WeakPtr;

  template <typename U, typename... XArgs>
  friend SharedPtr<U> MakeShared(XArgs&&...);

  template <typename U, typename XAlloc, typename... XArgs>
  friend SharedPtr<U> AllocateShared(const XAlloc&, XArgs&&...);

  template <typename Y>
  SharedPtr(Y* object_in_cb, detail::BaseControlBlock* control_block_ptr)
      : stored_ptr_(object_in_cb), cb_(control_block_ptr) {}

 public:
  constexpr SharedPtr() noexcept = default;
  constexpr SharedPtr(std::nullptr_t) noexcept : SharedPtr() {}

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  explicit SharedPtr(Y* ptr_val);

  template <typename Y, typename Deleter>
    requires std::convertible_to<Y*, T*>
  SharedPtr(Y* ptr_val, Deleter deleter_val);

  template <typename Y, typename Deleter, typename Alloc>
    requires std::convertible_to<Y*, T*>
  SharedPtr(Y* ptr_val, Deleter deleter_val, Alloc allocator_instance);

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  SharedPtr(const SharedPtr<Y>& other_ptr) noexcept;

  SharedPtr(const SharedPtr& other_ptr) noexcept;

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  SharedPtr(SharedPtr<Y>&& other_ptr) noexcept;

  SharedPtr(SharedPtr&& other_ptr) noexcept;

  template <typename Y>
  SharedPtr(const WeakPtr<Y>& weak_ref);

  ~SharedPtr();

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  SharedPtr& operator=(const SharedPtr<Y>& other_ptr) noexcept;

  SharedPtr& operator=(const SharedPtr& other_ptr) noexcept;

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  SharedPtr& operator=(SharedPtr<Y>&& other_ptr) noexcept;

  SharedPtr& operator=(SharedPtr&& other_ptr) noexcept;

  void reset() noexcept { SharedPtr().swap(*this); }

  template <typename Y>
    requires std::convertible_to<Y*, T*>
  void reset(Y* ptr_val) {
    SharedPtr(ptr_val).swap(*this);
  }

  template <typename Y, typename Deleter>
    requires std::convertible_to<Y*, T*>
  void reset(Y* ptr_val, Deleter deleter_val) {
    SharedPtr(ptr_val, std::move(deleter_val)).swap(*this);
  }

  template <typename Y, typename Deleter, typename Alloc>
    requires std::convertible_to<Y*, T*>
  void reset(Y* ptr_val, Deleter deleter_val, Alloc allocator_instance) {
    SharedPtr(ptr_val, std::move(deleter_val), std::move(allocator_instance))
        .swap(*this);
  }

  void swap(SharedPtr& other_ptr) noexcept;

  ElementType* get() const noexcept { return stored_ptr_; }

  T& operator*() const noexcept { return *get(); }

  T* operator->() const noexcept { return get(); }

  long use_count() const noexcept {
    return (cb_ != nullptr) ? cb_->shared_count_data : 0;
  }
};

template <typename T>
void SharedPtr<T>::swap(SharedPtr<T>& other_ptr) noexcept {
  using std::swap;
  swap(stored_ptr_, other_ptr.stored_ptr_);
  swap(cb_, other_ptr.cb_);
}

template <typename T>
SharedPtr<T>& SharedPtr<T>::operator=(SharedPtr&& other_ptr) noexcept {
  if (this == &other_ptr) {
    return *this;
  }
  SharedPtr temp(std::move(other_ptr));
  swap(temp);
  return *this;
}

template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
SharedPtr<T>& SharedPtr<T>::operator=(SharedPtr<Y>&& other_ptr) noexcept {
  if (this == &other_ptr) {
    return *this;
  }
  SharedPtr temp(std::move(other_ptr));
  swap(temp);
  return *this;
}

template <typename T>
SharedPtr<T>& SharedPtr<T>::operator=(const SharedPtr<T>& other_ptr) noexcept {
  if (cb_ == other_ptr.cb_) {
    return *this;
  }
  SharedPtr temp(other_ptr);
  swap(temp);
  return *this;
}

template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
SharedPtr<T>& SharedPtr<T>::operator=(const SharedPtr<Y>& other_ptr) noexcept {
  if (cb_ == other_ptr.cb_) {
    return *this;
  }
  SharedPtr temp(other_ptr);
  swap(temp);
  return *this;
}

template <typename T>
SharedPtr<T>::~SharedPtr() {
  if (cb_ != nullptr) {
    cb_->decrement_shared();
  }
}

template <typename T>
template <typename Y>
SharedPtr<T>::SharedPtr(const WeakPtr<Y>& weak_ref) {
  if (weak_ref.expired()) {
    stored_ptr_ = nullptr;
    cb_ = nullptr;
  } else {
    SharedPtr temp = weak_ref.lock();
    stored_ptr_ = temp.stored_ptr_;
    cb_ = temp.cb_;
    temp.stored_ptr_ = nullptr;
    temp.cb_ = nullptr;
  }
}

template <typename T>
SharedPtr<T>::SharedPtr(SharedPtr&& other_ptr) noexcept
    : stored_ptr_(other_ptr.stored_ptr_), cb_(other_ptr.cb_) {
  other_ptr.stored_ptr_ = nullptr;
  other_ptr.cb_ = nullptr;
}

template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
SharedPtr<T>::SharedPtr(SharedPtr<Y>&& other_ptr) noexcept
    : stored_ptr_(other_ptr.stored_ptr_), cb_(other_ptr.cb_) {
  other_ptr.stored_ptr_ = nullptr;
  other_ptr.cb_ = nullptr;
}

template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
SharedPtr<T>::SharedPtr(const SharedPtr<Y>& other_ptr) noexcept
    : stored_ptr_(other_ptr.stored_ptr_), cb_(other_ptr.cb_) {
  if (cb_ != nullptr) {
    cb_->increment_shared();
  }
}

template <typename T>
SharedPtr<T>::SharedPtr(const SharedPtr& other_ptr) noexcept
    : stored_ptr_(other_ptr.stored_ptr_), cb_(other_ptr.cb_) {
  if (cb_ != nullptr) {
    cb_->increment_shared();
  }
}

template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
SharedPtr<T>::SharedPtr(Y* ptr_val) {
  using Deleter = std::default_delete<Y>;
  using CBAllocatorForCBType = typename std::
      allocator_traits<std::allocator<char>>::template rebind_alloc<
          detail::PtrControlBlock<Y, Deleter, std::allocator<char>>>;

  CBAllocatorForCBType cb_alloc_instance;
  detail::PtrControlBlock<Y, Deleter, std::allocator<char>>* temp_cb = nullptr;

  try {
    temp_cb = std::allocator_traits<CBAllocatorForCBType>::allocate(
        cb_alloc_instance, 1);
    std::allocator_traits<CBAllocatorForCBType>::construct(
        cb_alloc_instance, temp_cb, ptr_val, Deleter(), std::allocator<char>());
    stored_ptr_ = ptr_val;
    cb_ = temp_cb;
  } catch (...) {
    if (temp_cb != nullptr) {
      std::allocator_traits<CBAllocatorForCBType>::deallocate(cb_alloc_instance,
                                                              temp_cb, 1);
    }
    Deleter()(ptr_val);
    throw;
  }
}

template <typename T>
template <typename Y, typename Deleter>
  requires std::convertible_to<Y*, T*>
SharedPtr<T>::SharedPtr(Y* ptr_val, Deleter deleter_val) {
  using CBAllocatorForCBType = typename std::
      allocator_traits<std::allocator<char>>::template rebind_alloc<
          detail::PtrControlBlock<Y, Deleter, std::allocator<char>>>;
  CBAllocatorForCBType cb_alloc_instance;
  detail::PtrControlBlock<Y, Deleter, std::allocator<char>>* temp_cb = nullptr;
  try {
    temp_cb = std::allocator_traits<CBAllocatorForCBType>::allocate(
        cb_alloc_instance, 1);
    std::allocator_traits<CBAllocatorForCBType>::construct(
        cb_alloc_instance, temp_cb, ptr_val, std::move(deleter_val),
        std::allocator<char>());
    stored_ptr_ = ptr_val;
    cb_ = temp_cb;
  } catch (...) {
    if (temp_cb != nullptr) {
      std::allocator_traits<CBAllocatorForCBType>::deallocate(cb_alloc_instance,
                                                              temp_cb, 1);
    }
    deleter_val(ptr_val);
    throw;
  }
}

template <typename T>
template <typename Y, typename Deleter, typename Alloc>
  requires std::convertible_to<Y*, T*>
SharedPtr<T>::SharedPtr(Y* ptr_val, Deleter deleter_val,
                        Alloc allocator_instance) {
  using ActualCBAllocator = typename std::allocator_traits<
      Alloc>::template rebind_alloc<detail::PtrControlBlock<Y, Deleter, Alloc>>;
  ActualCBAllocator cb_alloc(allocator_instance);
  detail::PtrControlBlock<Y, Deleter, Alloc>* temp_cb = nullptr;
  try {
    temp_cb = std::allocator_traits<ActualCBAllocator>::allocate(cb_alloc, 1);
    std::allocator_traits<ActualCBAllocator>::construct(
        cb_alloc, temp_cb, ptr_val, std::move(deleter_val), allocator_instance);
    stored_ptr_ = ptr_val;
    cb_ = temp_cb;
  } catch (...) {
    if (temp_cb != nullptr) {
      std::allocator_traits<ActualCBAllocator>::deallocate(cb_alloc, temp_cb,
                                                           1);
    }
    deleter_val(ptr_val);
    throw;
  }
}

template <typename T, typename... Args>
SharedPtr<T> MakeShared(Args&&... args) {
  using Allocator = std::allocator<T>;
  using ActualCBAllocator =
      typename std::allocator_traits<Allocator>::template rebind_alloc<
          detail::InPlaceControlBlock<T, Allocator>>;

  Allocator object_alloc_instance;
  ActualCBAllocator cb_alloc(object_alloc_instance);

  detail::InPlaceControlBlock<T, Allocator>* cb_ptr = nullptr;
  try {
    cb_ptr = std::allocator_traits<ActualCBAllocator>::allocate(cb_alloc, 1);
    ::new (static_cast<void*>(cb_ptr))
        detail::InPlaceControlBlock<T, Allocator>(object_alloc_instance,
                                                  std::forward<Args>(args)...);

    return SharedPtr<T>(cb_ptr->get_object_ptr(),
                        static_cast<detail::BaseControlBlock*>(cb_ptr));
  } catch (...) {
    if (cb_ptr != nullptr) {
      std::allocator_traits<ActualCBAllocator>::deallocate(cb_alloc, cb_ptr, 1);
    }
    throw;
  }
}

template <typename T, typename Alloc, typename... Args>
SharedPtr<T> AllocateShared(const Alloc& allocator_instance, Args&&... args) {
  using ActualCBAllocator = typename std::allocator_traits<
      Alloc>::template rebind_alloc<detail::InPlaceControlBlock<T, Alloc>>;
  ActualCBAllocator cb_alloc(allocator_instance);

  detail::InPlaceControlBlock<T, Alloc>* cb_ptr = nullptr;
  try {
    cb_ptr = std::allocator_traits<ActualCBAllocator>::allocate(cb_alloc, 1);
    ::new (static_cast<void*>(cb_ptr)) detail::InPlaceControlBlock<T, Alloc>(
        allocator_instance, std::forward<Args>(args)...);

    return SharedPtr<T>(cb_ptr->get_object_ptr(),
                        static_cast<detail::BaseControlBlock*>(cb_ptr));
  } catch (...) {
    if (cb_ptr != nullptr) {
      std::allocator_traits<ActualCBAllocator>::deallocate(cb_alloc, cb_ptr, 1);
    }
    throw;
  }
}

template <typename T>
class WeakPtr {
 public:
  using ElementType = T;

 private:
  detail::BaseControlBlock* cb_ = nullptr;

  template <typename U>
  friend class WeakPtr;
  template <typename U>
  friend class SharedPtr;

 public:
  constexpr WeakPtr() noexcept = default;

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  WeakPtr(const SharedPtr<Y>& shared_ref) noexcept;

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  WeakPtr(const WeakPtr<Y>& other_ptr) noexcept;

  WeakPtr(const WeakPtr& other_ptr) noexcept;

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  WeakPtr(WeakPtr<Y>&& other_ptr) noexcept : cb_(other_ptr.cb_) {
    other_ptr.cb_ = nullptr;
  }

  WeakPtr(WeakPtr&& other_ptr) noexcept : cb_(other_ptr.cb_) {
    other_ptr.cb_ = nullptr;
  }

  ~WeakPtr();

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  WeakPtr& operator=(const WeakPtr<Y>& other_ptr) noexcept;

  WeakPtr& operator=(const WeakPtr& other_ptr) noexcept;

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  WeakPtr& operator=(const SharedPtr<Y>& shared_ref) noexcept;

  template <typename Y>
    requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
  WeakPtr& operator=(WeakPtr<Y>&& other_ptr) noexcept;

  WeakPtr& operator=(WeakPtr&& other_ptr) noexcept;

  void reset() noexcept { WeakPtr().swap(*this); }

  void swap(WeakPtr& other_ptr) noexcept;

  long use_count() const noexcept {
    return (cb_ != nullptr) ? cb_->shared_count_data : 0;
  }

  bool expired() const noexcept { return use_count() == 0; }

  SharedPtr<T> lock() const noexcept;

  template <class Y>
  bool owner_before(const SharedPtr<Y>& other_ptr) const noexcept {
    return cb_ < other_ptr.cb_;
  }

  template <class Y>
  bool owner_before(const WeakPtr<Y>& other_ptr) const noexcept {
    return cb_ < other_ptr.cb_;
  }
};

template <typename T>
SharedPtr<T> WeakPtr<T>::lock() const noexcept {
  if (expired() || (cb_ == nullptr)) {
    return SharedPtr<T>();
  }
  return SharedPtr<T>(static_cast<T*>(cb_->get_ptr()), cb_, true);
}

template <typename T>
void WeakPtr<T>::swap(WeakPtr& other_ptr) noexcept {
  using std::swap;
  swap(cb_, other_ptr.cb_);
}

template <typename T>
WeakPtr<T>& WeakPtr<T>::operator=(WeakPtr<T>&& other_ptr) noexcept {
  WeakPtr temp(std::move(other_ptr));
  swap(temp);
  return *this;
}

template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
WeakPtr<T>& WeakPtr<T>::operator=(WeakPtr<Y>&& other_ptr) noexcept {
  WeakPtr temp(std::move(other_ptr));
  swap(temp);
  return *this;
}

template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
WeakPtr<T>& WeakPtr<T>::operator=(const SharedPtr<Y>& shared_ref) noexcept {
  WeakPtr temp(shared_ref);
  swap(temp);
  return *this;
}

template <typename T>
WeakPtr<T>& WeakPtr<T>::operator=(const WeakPtr& other_ptr) noexcept {
  WeakPtr temp(other_ptr);
  swap(temp);
  return *this;
}

template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
WeakPtr<T>& WeakPtr<T>::operator=(const WeakPtr<Y>& other_ptr) noexcept {
  WeakPtr temp(other_ptr);
  swap(temp);
  return *this;
}

template <typename T>
WeakPtr<T>::WeakPtr(const WeakPtr& other_ptr) noexcept : cb_(other_ptr.cb_) {
  if (cb_ != nullptr) {
    cb_->increment_weak();
  }
}

template <typename T>
WeakPtr<T>::~WeakPtr() {
  if (cb_ != nullptr) {
    cb_->decrement_weak();
  }
}
template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
WeakPtr<T>::WeakPtr(const WeakPtr<Y>& other_ptr) noexcept : cb_(other_ptr.cb_) {
  if (cb_ != nullptr) {
    cb_->increment_weak();
  }
}

template <typename T>
template <typename Y>
  requires std::convertible_to<typename SharedPtr<Y>::ElementType*, T*>
WeakPtr<T>::WeakPtr(const SharedPtr<Y>& shared_ref) noexcept
    : cb_(shared_ref.cb_) {
  if (cb_ != nullptr) {
    cb_->increment_weak();
  }
}