/* This file is part of bindgen
 *   See: https://github.com/Papierkorb/bindgen
 *
 * This file is licensed under the following "public domain" license.
 * IT APPLIES ONLY TO THIS FILE `bindgen_helper.h` AND NOT TO ANY OTHER FILE.
 *
 * This is free and unencumbered software released into the public domain.
 *
 * Anyone is free to copy, modify, publish, use, compile, sell, or
 * distribute this software, either in source code form or as a compiled
 * binary, for any purpose, commercial or non-commercial, and by any
 * means.
 *
 * In jurisdictions that recognize copyright laws, the author or authors
 * of this software dedicate any and all copyright interest in the
 * software to the public domain. We make this dedication for the benefit
 * of the public at large and to the detriment of our heirs and
 * successors. We intend this dedication to be an overt act of
 * relinquishment in perpetuity of all present and future rights to this
 * software under copyright law.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR
 * OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
 * ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
 * OTHER DEALINGS IN THE SOFTWARE.
 *
 * For more information, please refer to <http://unlicense.org/>
 */

 /*********************** TAKE CARE WHEN CHANGING THINGS ***********************
 * This file may be a symlink, pointing at the `bindgen_helper.hpp` inside the *
 * shard installation directory of `bindgen`.  It is *not* a local copy!   If  *
 * you want to make changes, make sure that you have your own copy first, and  *
 * only then do changes.  Otherwise a bindgen update may override your changes.*
 ******************************************************************************/

#ifndef BINDGEN_HELPER_HPP
#define BINDGEN_HELPER_HPP

#include <gc/gc.h> // Boehm GC
#include <gc/gc_mark.h> // GC_get_kind_and_size()
#include <string.h>
#include <stdlib.h> // abort()
#include <stdio.h> // fprintf()
#include <stdint.h> // uintptr_t

// Helper structure to transfer a `String` between C/C++ and Crystal.
typedef struct CrystalString { // C compatibility
  const char *ptr;
  int size;
} CrystalString;

// Compiler branching hint
#define bindgen_likely(x) __builtin_expect(!!(x), 1)

static __attribute__((noreturn)) void bindgen_fatal_panic(const char *message) {
  fprintf(stderr, "Fatal error in bindings: %s\n", message);
  abort();
}

#ifdef __cplusplus
#include <gc/gc_cpp.h>
#include <atomic>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <type_traits>
#include <typeindex>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>

// The wrapper functions return copied structures by value, which Crystal knows
// as `lib struct` of the same layout.  Clang warns if such a type isn't a POD,
// which already is the case if it has a constructor.
#ifdef __clang__
#pragma clang diagnostic ignored "-Wreturn-type-c-linkage"
#endif

// The glue calls the methods declared `[[deprecated]]` it wraps, which the
// Crystal side marks `@[Deprecated]`, unless `ignore_deprecated` drops them.
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif

#if defined(__GXX_RTTI) || defined(_CPPRTTI)
#define BINDGEN_HAS_RTTI 1
#define BINDGEN_TYPEID(T) (&typeid(T))
#else
#define BINDGEN_HAS_RTTI 0
#define BINDGEN_TYPEID(T) (nullptr)
#endif

// Downcast used by `#to?` of the Crystal wrappers.  Without RTTI, like Qt's
// `-fno-rtti` builds, the cast can't be checked: it fails at run-time instead.
template <typename To, typename From>
static To bindgen_dynamic_cast(From *from) {
#if BINDGEN_HAS_RTTI
  return dynamic_cast<To>(from);
#else
  (void)from;
  bindgen_fatal_panic("Downcasting with #to? needs C++ RTTI, which is disabled");
#endif
}

/* Holds the `CrystalProc` *proc* for the lambda a `std::function` argument is
 * built from, see SPEC.md §2.2.6.  The copy lives in memory the GC scans but
 * doesn't collect, so the Crystal closure the proc refers to stays alive as
 * long as the `std::function`, which C++ may store anywhere, and is freed
 * with the last copy of the lambda.  A plain copy in the lambda wouldn't do:
 * memory C++ allocates, like the `std::function`'s or that of the object
 * storing it, isn't scanned.
 */
template <typename Proc>
static std::shared_ptr<Proc> bindgen_hold_proc(const Proc &proc) {
  Proc *held = new (NoGC) Proc(proc);
  return std::shared_ptr<Proc>(held, [](Proc *p) { GC_FREE(p); });
}

/* Allocates with `malloc`, for memory allocated while holding a lock: The
 * `operator new` below allocates on the GC heap, which may start a collection
 * and run finalizers, whose destructors may want the same lock.
 */
template <typename T>
struct BindgenMallocAllocator {
  typedef T value_type;

  BindgenMallocAllocator() noexcept { }
  template <typename U> BindgenMallocAllocator(const BindgenMallocAllocator<U> &) noexcept { }

  T *allocate(std::size_t count) {
    void *memory = std::malloc(count * sizeof(T));
    if (memory == nullptr) throw std::bad_alloc();
    return static_cast<T *>(memory);
  }

  void deallocate(T *memory, std::size_t) noexcept { std::free(memory); }

  template <typename U> bool operator==(const BindgenMallocAllocator<U> &) const noexcept { return true; }
  template <typename U> bool operator!=(const BindgenMallocAllocator<U> &) const noexcept { return false; }
};

/* Declared before its use in `BindgenTypeDiscovery`, which argument-dependent
 * lookup only finds for a class with a base in the global namespace.
 */
extern "C" __attribute__((weak)) void *bindgen_crystal_object(void *object);

/* Type discovery, see SPEC.md §2.3.7: finds the wrapped class of the object a
 * `Base` pointer points to, so that the wrapper is of the most derived class
 * the binding knows.  The generated `DISCOVER` function of a class holds the
 * table of the wrapped classes inheriting from it in Crystal, the deepest
 * first, each with the `id` the Crystal side maps to the wrapper class and a
 * `dynamic_cast` to it.  The dynamic type is looked up by `typeid`; a type not
 * in the table, like a private sub-class or the shadow class of a Crystal
 * sub-class, is walked through the casts once, and the result remembered.
 * `crystal` receives the Crystal object which constructed the object, see
 * `bindgen_crystal_object`, or null; the Crystal side checks its class and
 * prefers it.  Without RTTI, or for a null pointer, nothing is discovered:
 * `id` is 0 and the pointer is returned as is, which the Crystal side wraps as
 * the class declared.
 */
template <typename Base>
struct BindgenTypeDiscovery {
  struct Entry {
    const std::type_info *type;
    int id;
    void *(*cast)(Base *);
  };

  typedef BindgenMallocAllocator<std::pair<const std::type_index, const Entry *>> KnownAllocator;

  const std::vector<Entry, BindgenMallocAllocator<Entry>> entries;
  std::unordered_map<std::type_index, const Entry *, std::hash<std::type_index>, std::equal_to<std::type_index>, KnownAllocator> known;
  std::mutex mutex;

  BindgenTypeDiscovery(std::initializer_list<Entry> list) : entries(list) {
#if BINDGEN_HAS_RTTI
    for (const Entry &entry : entries) {
      known.emplace(std::type_index(*entry.type), &entry);
    }
    known.emplace(std::type_index(typeid(Base)), nullptr);
#endif
  }

  void *discover(Base *self, int *id, void **crystal) {
    *crystal = self ? bindgen_crystal_object(self) : nullptr;

#if BINDGEN_HAS_RTTI
    if (self) {
      std::lock_guard<std::mutex> lock(mutex);
      std::type_index type(typeid(*self));
      auto it = known.find(type);

      if (it == known.end()) {
        const Entry *found = nullptr;
        for (const Entry &entry : entries) {
          if (entry.cast(self)) {
            found = &entry;
            break;
          }
        }

        it = known.emplace(type, found).first;
      }

      if (const Entry *entry = it->second) {
        *id = entry->id;
        return entry->cast(self);
      }
    }
#endif

    *id = 0;
    return self;
  }
};

// Break C++'s encapsulation to allow easy wrapping of protected methods.
#define protected public

// The result points into `str`, whose owner has to keep it alive.
static CrystalString bindgen_stdstring_to_crystal(const std::string &str) {
  return CrystalString{ str.data(), static_cast<int>(str.size()) };
}

// A temporary, like the result of a function returning a `std::string` by
// value, is destroyed before the wrapper function returns.  Its bytes are
// copied into memory owned by the GC, so that they outlive the call.
static CrystalString bindgen_stdstring_to_crystal(const std::string &&str) {
  char *copy = static_cast<char *>(GC_MALLOC_ATOMIC(str.size() + 1));
  memcpy(copy, str.data(), str.size());
  copy[str.size()] = '\0';
  return CrystalString{ copy, static_cast<int>(str.size()) };
}

static std::string bindgen_crystal_to_stdstring(CrystalString str) {
  return std::string(str.ptr, str.size);
}

/* Wrapper for a Crystal `Slice`, see `Binding::CrystalSlice`.  `pointer` and
 * `size` lead, as in earlier versions which lacked `read_only`.
 */
struct CrystalSlice {
  const void *pointer;
  int size;
  bool read_only;
};

template<typename T, std::size_t N>
/*constexpr*/ CrystalSlice bindgen_array_to_slice(T (&arr)[N]) noexcept {
  return CrystalSlice{ arr, static_cast<int>(N), std::is_const<T>::value };
}

/* Wrapper for a C array of wrapped class instances, see `Binding::CrystalArray`
 * and `BindgenHelper::ArrayView`.  `assign` copy-assigns the element at its
 * second argument to the one at its first, it's null if `T` can't be
 * copy-assigned.
 */
struct CrystalArray {
  const void *pointer;
  int size;
  bool read_only;
  int element_size;
  void (*assign)(void *, const void *);
};

template<typename T>
void bindgen_array_assign(void *dst, const void *src) {
  *static_cast<T *>(dst) = *static_cast<const T *>(src);
}

template<typename T>
typename std::enable_if<std::is_copy_assignable<T>::value, void (*)(void *, const void *)>::type
bindgen_array_assigner() noexcept {
  return &bindgen_array_assign<T>;
}

template<typename T>
typename std::enable_if<!std::is_copy_assignable<T>::value, void (*)(void *, const void *)>::type
bindgen_array_assigner() noexcept {
  return nullptr;
}

template<typename T, std::size_t N>
CrystalArray bindgen_array_to_view(T (&arr)[N]) noexcept {
  return CrystalArray{
    arr, static_cast<int>(N), std::is_const<T>::value,
    static_cast<int>(sizeof(T)), bindgen_array_assigner<T>()
  };
}

/* Names the type `T` where C++'s declarator syntax can't, like a parameter
 * referring to an array: `bindgen_type<int [4]> &a` is `int (&a)[4]`.
 */
template<typename T>
using bindgen_type = T;

/* The address of `value`, also of a temporary, which lives until the end of
 * the full expression: a `CrystalProc` receives structures by pointer, and
 * only reads them.
 */
template <typename T>
T *bindgen_address(const T &value) {
  return const_cast<T *>(&value);
}

template <typename T> GCCleanUpFunc bindgen_gc_finalizer();
static void *bindgen_crystal_object_of(const void *object);

template <typename T>
static bool bindgen_exactly(const T &value, std::true_type /* polymorphic */) {
#if BINDGEN_HAS_RTTI
  return typeid(value) == typeid(T);
#else
  return false;
#endif
}

template <typename T>
static bool bindgen_exactly(const T &, std::false_type) { return true; }

/* The object the Crystal override or block gets for a `const T &`: a copy, as
 * C++ code passes temporaries this way, and Crystal code may store the argument.
 * One a Crystal object constructed is passed itself, as it's wrapped by that
 * object, and so is one of a sub-class, which the copy would cut off.
 */
template <typename T>
static T *bindgen_callback_argument(const T &value) {
  if (!bindgen_exactly(value, std::is_polymorphic<T>()) || bindgen_crystal_object_of(&value)) {
    return const_cast<T *>(&value);
  }

  return ::new (UseGC, bindgen_gc_finalizer<T>()) T(value);
}

template <typename T>
static T *bindgen_default_object(std::true_type) { return ::new (UseGC, bindgen_gc_finalizer<T>()) T(); }

template <typename T>
static T *bindgen_default_object(std::false_type) {
  bindgen_fatal_panic("A callback raised which returns an object of a class without a default constructor");
  return nullptr;
}

/* The object a Crystal override or block returned, which C++ takes by value or
 * reference.  It's null if the callback raised, see `BindgenHelper.rescued`: C++
 * gets a default-constructed object then.
 */
template <typename T>
static T &bindgen_callback_result(T *result) {
  return result ? *result : *bindgen_default_object<T>(std::is_default_constructible<T>());
}

/* Wrapper for a Crystal `Proc`. */
template<typename T, typename ... Args>
struct CrystalProc {
  union {
    T (*withSelf)(void *, Args ...);
    T (*withoutSelf)(Args ...);
  };

  void *self;

  CrystalProc() : withSelf(nullptr), self(nullptr) { }

  inline bool isValid() const {
    return (withSelf != nullptr);
  }

  /* Fun fact: If the Crystal `Proc` doesn't capture any context, it won't
   * allocate any - But also don't expect any!  We have to accomodate for this
   * by only passing `this->self` iff it is non-NULL.
   */

  T operator()(Args ... arguments) const {
    if (this->self) {
      return this->withSelf(this->self, arguments...);
    } else {
      return this->withoutSelf(arguments...);
    }
  }
};

/* The global `operator new` and `operator delete` of a program with a binding,
 * in place of those of libgccpp, which `-lgccpp` isn't needed for any more.
 * In a thread the GC knows, one Crystal created, `new` allocates on the GC
 * heap, uncollectable: memory the GC scans but never frees, so the Crystal
 * objects C++ code stores there, like the `Proc` of a signal connection, live
 * on with it, see SPEC.md.  In a thread the GC doesn't know, one the library
 * created, like a Qt worker thread, `new` allocates with `malloc`: the GC
 * can't collect from a thread it doesn't know, and it would run finalizers,
 * Crystal code, there.  Only the main thread stores Crystal objects into C++
 * memory anyway.  `delete` tells the two apart by the memory.
 *
 * The replacement of libgccpp allocated everything on the GC heap, in whichever
 * thread: on Linux, where the library's own `new` didn't reach it, Crystal
 * objects C++ stored were collectable; on macOS, where dyld makes every image
 * share one `operator new`, Qt's threads allocated from the GC.  Weak, like
 * the hooks: one definition serves all bindings of a program.  Aligned
 * allocation keeps the ones of the C++ runtime.
 */
// Declared by gc.h with `GC_THREADS` only, which the generated code doesn't
// define; the GC of a Crystal program has threads.
extern "C" int GC_thread_is_registered(void);

static bool bindgen_thread_allocates_from_gc() noexcept {
  static thread_local signed char uses_gc = 0; // Not decided yet
  if (uses_gc == 0) {
    if (!GC_is_init_called()) return false; // Static initialization: before the GC
    uses_gc = GC_thread_is_registered() ? 1 : -1;
  }
  return uses_gc > 0;
}

/* Set while `operator new` allocates from the GC in this thread, which may run
 * finalizers: the C++ code allocating may hold a lock, or be in the middle of
 * changing a container, which a destructor uses too.  So the finalizers queue
 * their objects then, like those running in another thread.
 */
extern "C" __attribute__((weak)) bool *bindgen_allocating() {
  static thread_local bool allocating = false;
  return &allocating;
}

static void *bindgen_allocate(std::size_t size) noexcept {
  if (size == 0) size = 1;
  if (!bindgen_thread_allocates_from_gc()) return std::malloc(size);

  bool *allocating = bindgen_allocating();
  const bool nested = *allocating;
  *allocating = true;
  void *memory = GC_MALLOC_UNCOLLECTABLE(size);
  *allocating = nested;
  return memory;
}

/* Is the allocation at *base* of an uncollectable kind of the GC,
 * `UNCOLLECTABLE` or `AUNCOLLECTABLE` of its private header?  Only
 * `GC_MALLOC_UNCOLLECTABLE` and `bindgen_allocate` allocate these.
 */
static bool bindgen_uncollectable(void *base) noexcept {
  int kind = GC_get_kind_and_size(base, nullptr);
  return kind == 2 || kind == 3;
}

static void bindgen_leave_to_gc(void *base, void *object) noexcept;

static void bindgen_deallocate(void *memory) noexcept {
  if (memory == nullptr) return;
  if (!GC_is_init_called() || !GC_is_heap_ptr(memory)) {
    std::free(memory);
    return;
  }

  // Collectable memory isn't from `bindgen_allocate`: C++ deletes an object
  // Crystal allocated, whose class has no virtual destructor.
  void *base = GC_base(memory);
  if (base == nullptr || bindgen_uncollectable(base)) {
    GC_FREE(memory);
  } else {
    bindgen_leave_to_gc(base, memory);
  }
}

static void *bindgen_allocate_or_throw(std::size_t size) {
  void *memory = bindgen_allocate(size);
  if (memory == nullptr) throw std::bad_alloc();
  return memory;
}

// Called by the placement `operator new` of gc_cpp.h when the GC is out of
// memory; libgccpp defined it.
__attribute__((weak)) void GC_throw_bad_alloc() { throw std::bad_alloc(); }

__attribute__((weak)) void *operator new(std::size_t size) { return bindgen_allocate_or_throw(size); }
__attribute__((weak)) void *operator new[](std::size_t size) { return bindgen_allocate_or_throw(size); }
__attribute__((weak)) void *operator new(std::size_t size, const std::nothrow_t &) noexcept { return bindgen_allocate(size); }
__attribute__((weak)) void *operator new[](std::size_t size, const std::nothrow_t &) noexcept { return bindgen_allocate(size); }
__attribute__((weak)) void operator delete(void *memory) noexcept { bindgen_deallocate(memory); }
__attribute__((weak)) void operator delete[](void *memory) noexcept { bindgen_deallocate(memory); }
__attribute__((weak)) void operator delete(void *memory, std::size_t) noexcept { bindgen_deallocate(memory); }
__attribute__((weak)) void operator delete[](void *memory, std::size_t) noexcept { bindgen_deallocate(memory); }
__attribute__((weak)) void operator delete(void *memory, const std::nothrow_t &) noexcept { bindgen_deallocate(memory); }
__attribute__((weak)) void operator delete[](void *memory, const std::nothrow_t &) noexcept { bindgen_deallocate(memory); }

/* Functions called with the address of a wrapped object as C++ destroys it:
 * `delete` by C++ code owning it, like a Qt parent.  The generated module
 * registers `BindgenHelper.release`, so an object C++ deletes is released
 * from `keep_alive` without the program telling.  One list serves all bindings
 * of a program, as the definitions are weak and the linker keeps one of them:
 * each binding releases only the addresses it knows.  The list has no
 * destructor, as objects may be destroyed at exit, after static destructors.
 */
typedef void (*BindgenDestroyedHook)(void *);

struct BindgenDestroyedHooks {
  BindgenDestroyedHook hooks[16];
  int count;
};

extern "C" __attribute__((weak)) BindgenDestroyedHooks *bindgen_destroyed_hooks() {
  static BindgenDestroyedHooks hooks; // Zero-initialized
  return &hooks;
}

extern "C" __attribute__((weak)) void bindgen_add_destroyed_hook(BindgenDestroyedHook hook) {
  BindgenDestroyedHooks *hooks = bindgen_destroyed_hooks();
  if (hooks->count == static_cast<int>(sizeof(hooks->hooks) / sizeof(hooks->hooks[0]))) {
    bindgen_fatal_panic("Too many bindings registered a destroyed hook");
  }
  hooks->hooks[hooks->count++] = hook;
}

static void bindgen_notify_destroyed(void *object) {
  BindgenDestroyedHooks *hooks = bindgen_destroyed_hooks();
  for (int i = 0; i < hooks->count; ++i) hooks->hooks[i](object);
}

/* The key of the wrapped object at `object` in the table of kept objects of
 * `BindgenHelper`: the start of its GC allocation, so a pointer to a secondary
 * base of it, like the `QPaintDevice` of a `QWidget`, finds the same entry as
 * the object and as the destroyed hooks.  Null for an object C++ created: one
 * off the GC heap, or one the `operator new` above allocated uncollectable,
 * which the GC never frees.  Keeping its wrapper would keep
 * nothing C++ uses, and the entry would outlive the object, as nothing tells of
 * its deletion.  Weak, like the hooks: one definition serves all bindings.
 */
extern "C" __attribute__((weak)) void *bindgen_kept_key(void *object) {
  void *base = GC_base(object);
  return base == nullptr || bindgen_uncollectable(base) ? nullptr : base;
}

/* The bookkeeping of an object constructed from Crystal, the first base of
 * `CrystalGCCleanupWrapper<T>`.  Being its first dynamic base, it's its primary
 * base (Itanium C++ ABI), at the start of the allocation for every `T`, also a
 * dynamic one and the shadow subclass of `Processor::VirtualOverride`.  So the
 * glue of a method, which only has the `T *` of an object, finds it through
 * `GC_base`, see `bindgen_gc_object`.
 */
struct BindgenGCObject {
  BindgenGCObject() { }
  virtual ~BindgenGCObject() { }

  // Belongs to this object: a copy starts without dependencies.
  BindgenGCObject(const BindgenGCObject &) { }
  BindgenGCObject &operator=(const BindgenGCObject &) { return *this; }

  /* The objects this one depends on, see `bindgen_depends_on`: One pointer, or
   * a pointer to a GC-allocated array of them.  Only there for the GC to find
   * them when it scans this object.
   */
  void *bindgen_dependencies = nullptr;

  /* Set by the destructor, so the finalizer skips an object C++ destroyed,
   * and by the finalizer, so the destructor doesn't tell the hooks.
   */
  bool bindgen_destroyed = false;

  /* The Crystal object which constructed this one, see
   * `bindgen_set_crystal_object`: the type discovery hands it out again, so a
   * pointer to the object coming back from C++ is wrapped by the same Crystal
   * object (SPEC.md §2.3.7).  A weak reference: the pointer is hidden from the
   * GC and registered as a disappearing link, which the GC clears once the
   * Crystal object is unreachable.  A reference the GC saw would be a cycle
   * through this object, which keeps the finalizer, the destructor, from ever
   * running.  `bindgen_crystal_wrapped` is the address the Crystal object
   * wraps, the `T *` of the `CrystalGCCleanupWrapper<T>`: a pointer to a
   * secondary base, or to a member object, isn't wrapped by it.  A copy
   * starts without one.
   */
  void *bindgen_crystal = nullptr;
  void *bindgen_crystal_wrapped = nullptr;

  /* Tells a `BindgenGCObject` from other memory at the start of an allocation,
   * like a class allocated as it is or a Crystal object embedding a structure:
   * Its own address, scrambled so the GC doesn't take it for a pointer.
   */
  uintptr_t bindgen_check = bindgen_check_for(this);

  static uintptr_t bindgen_check_for(const BindgenGCObject *object) {
    return reinterpret_cast<uintptr_t>(object) ^ static_cast<uintptr_t>(0x5a17c0debe11a5edULL);
  }
};

/* Remembers *crystal*, the Crystal object which constructed the object at
 * *object*, in its `BindgenGCObject`, if it has one.  Weak, like the hooks.
 */
extern "C" __attribute__((weak)) void bindgen_set_crystal_object(void *object, void *crystal);

/* The Crystal object which constructed the object at *object*, if that is the
 * address it wraps, else null.  Weak, like the hooks.
 */
extern "C" __attribute__((weak)) void *bindgen_crystal_object(void *object);

/* The `BindgenGCObject` of the object at *self*, which may point into it, like
 * at the `T` of a `CrystalGCCleanupWrapper<T>`, or null if the object isn't one
 * constructed from Crystal.
 */
static BindgenGCObject *bindgen_gc_object(const void *self) {
  void *base = GC_base(const_cast<void *>(self));
  if (base == nullptr) return nullptr; // Not created by the binding
  if (GC_size(base) < sizeof(BindgenGCObject)) return nullptr;

  auto *object = static_cast<BindgenGCObject *>(base);
  if (object->bindgen_check != BindgenGCObject::bindgen_check_for(object)) return nullptr;
  return object;
}

/* Called by `operator delete` for the *object* C++ code just destroyed, in the
 * collectable allocation at *base*.  The GC must neither finalize the object
 * again, nor may an allocation with a finalizer be freed, so it reclaims the
 * memory once nothing refers to it, see
 * `CrystalGCCleanupWrapper::operator delete`.
 */
static void bindgen_leave_to_gc(void *base, void *object) noexcept {
  GC_register_finalizer_ignore_self(base, nullptr, nullptr, nullptr, nullptr);

  if (BindgenGCObject *gc_object = bindgen_gc_object(base)) {
    if (gc_object->bindgen_destroyed) return;
    gc_object->bindgen_destroyed = true; // The finalizer may be queued already
  }

  bindgen_notify_destroyed(object);
}

/* The Crystal object of *gc_object*, or null.  The GC clears the hidden pointer
 * once it found the Crystal object unreachable, maybe in another thread just
 * now, so it's read holding the GC's lock, as gc.h demands.
 */
static void *bindgen_reveal_crystal(BindgenGCObject *gc_object) {
  auto reveal = [](void *object) -> void * {
    void *hidden = static_cast<BindgenGCObject *>(object)->bindgen_crystal;
    return hidden ? GC_REVEAL_POINTER(reinterpret_cast<GC_hidden_pointer>(hidden)) : nullptr;
  };

  return GC_call_with_alloc_lock(reveal, gc_object);
}

extern "C" __attribute__((weak)) void bindgen_set_crystal_object(void *object, void *crystal) {
  BindgenGCObject *gc_object = bindgen_gc_object(object);
  if (gc_object == nullptr) return;

  gc_object->bindgen_crystal = reinterpret_cast<void *>(GC_HIDE_POINTER(crystal));
  gc_object->bindgen_crystal_wrapped = object;
  GC_general_register_disappearing_link(&gc_object->bindgen_crystal, crystal);
}

extern "C" __attribute__((weak)) void *bindgen_crystal_object(void *object) {
  BindgenGCObject *gc_object = bindgen_gc_object(object);
  if (gc_object == nullptr || gc_object->bindgen_crystal_wrapped != object) return nullptr;

  return bindgen_reveal_crystal(gc_object);
}

/* The thread which destroys the objects the GC finalizes: the main thread,
 * which runs the static initializers.  The GC runs a finalizer in the thread
 * whose allocation triggered the collection, which may be any thread
 * registered with it: Crystal's monitor thread allocates while it sleeps, as
 * of Crystal 1.22.  The objects of a library like Qt must be destroyed in the
 * thread they live in, the main thread as a rule, and a destructor telling the
 * hooks calls into Crystal, which is at home there.  So a finalizer in another
 * thread queues its object for the main thread instead, see
 * `bindgen_defer_destruction`.
 */
static const std::thread::id bindgen_main_thread = std::this_thread::get_id();

// May a finalizer destroy its object now?  Not inside of `operator new` either.
static bool bindgen_can_destroy() {
  return std::this_thread::get_id() == bindgen_main_thread && !*bindgen_allocating();
}

/* An object finalized in another thread, waiting for the main thread to
 * destroy it.  The nodes are in uncollectable memory, which the GC scans but
 * never frees, so the object stays reachable, with everything it refers to,
 * until it is destroyed.
 */
struct BindgenPendingDestruction {
  void *object;
  void (*destroy)(void *);
  BindgenPendingDestruction *next;
};

// The objects waiting to be destroyed, most recent first.  One list serves all
// bindings of a program, like the destroyed hooks.
extern "C" __attribute__((weak)) std::atomic<BindgenPendingDestruction *> *bindgen_pending_destructions() {
  static std::atomic<BindgenPendingDestruction *> first{nullptr};
  return &first;
}

// Queues *object* for the main thread to destroy with *destroy*.
static void bindgen_defer_destruction(void *object, void (*destroy)(void *)) {
  auto *node = static_cast<BindgenPendingDestruction *>(GC_MALLOC_UNCOLLECTABLE(sizeof(BindgenPendingDestruction)));
  if (node == nullptr) bindgen_fatal_panic("Out of memory queueing an object for destruction");
  node->object = object;
  node->destroy = destroy;

  std::atomic<BindgenPendingDestruction *> *first = bindgen_pending_destructions();
  node->next = first->load(std::memory_order_relaxed);
  while (!first->compare_exchange_weak(node->next, node, std::memory_order_release, std::memory_order_relaxed)) { }
}

/* Destroys the objects whose finalizers ran in other threads, or inside of
 * `operator new`, in the order the GC finalized them.  Called in the main
 * thread: by every finalizer running there, so the objects follow the program's
 * own garbage, as the glue constructs an object, and by
 * `BindgenHelper.destroy_pending`.
 */
extern "C" __attribute__((weak)) void bindgen_destroy_pending() {
  if (bindgen_pending_destructions()->load(std::memory_order_relaxed) == nullptr) return;
  BindgenPendingDestruction *node = bindgen_pending_destructions()->exchange(nullptr, std::memory_order_acquire);
  if (node == nullptr) return;

  BindgenPendingDestruction *oldest_first = nullptr;
  while (node) {
    BindgenPendingDestruction *next = node->next;
    node->next = oldest_first;
    oldest_first = node;
    node = next;
  }

  while (oldest_first) {
    BindgenPendingDestruction *next = oldest_first->next;
    oldest_first->destroy(oldest_first->object);
    GC_FREE(oldest_first);
    oldest_first = next;
  }
}

template <typename T>
struct CrystalGCCleanupWrapper: public BindgenGCObject, public T
{
  /* Called by the glue only, so this is a good time for the destructions which
   * finalizers inside of the other `operator new` put off: the program may
   * collect garbage nowhere else.  `T` may have an `operator new` of its own.
   */
  static void *operator new(std::size_t size, GCPlacement placement) {
    if (bindgen_can_destroy()) bindgen_destroy_pending();
    return ::operator new(size, placement);
  }

  using T::T;

  // Copy constructors aren't inherited.
  CrystalGCCleanupWrapper(const T &other) : T(other) { }

  /* Tells the hooks when C++ destroys the object.  The GC finalizer marked the
   * object before: It finalizes only an unreachable object, which nothing keeps
   * alive, so there's nothing to tell.  The objects this destructor deletes in
   * turn, like the children of a Qt parent, are told about.
   */
  ~CrystalGCCleanupWrapper() override {
    if (bindgen_destroyed) return;
    bindgen_destroyed = true;
    bindgen_notify_destroyed(static_cast<T *>(this));
  }

  /* C++ code owning this object, like a Qt parent, destroys it with `delete`.
   * This runs the destructor, but leaves the memory to the GC: When the object
   * and its owner became unreachable in the same collection, the GC queued the
   * finalizers of both already, and the one of the object would run on freed,
   * cleared memory.  `bindgen_cleanup` skips a destroyed object instead, and
   * the GC reclaims the memory once nothing refers to it.
   */
  static void operator delete(void *) { }
  static void operator delete(void *, GCPlacement) { }

  // `T` may declare members of these names too.
  using BindgenGCObject::bindgen_dependencies;
  using BindgenGCObject::bindgen_destroyed;

private:
  /* The finalizer.  In the main thread it destroys the object,
   * after the objects finalized in other threads, which queued them for it,
   * see `bindgen_defer_destruction`; in another thread it queues the object.
   */
  static void bindgen_cleanup(void *base, void *displacement) {
    auto *self = reinterpret_cast<CrystalGCCleanupWrapper *>(static_cast<char *>(base) + reinterpret_cast<ptrdiff_t>(displacement));
    if (self->bindgen_destroyed) return;

    if (!bindgen_can_destroy()) {
      bindgen_defer_destruction(self, bindgen_destroy);
      return;
    }

    bindgen_destroy_pending();
    bindgen_destroy(self);
  }

  // Destroys the object at *object*, unless C++ destroyed it meanwhile, as the
  // owner of an object waiting for the main thread may have.
  static void bindgen_destroy(void *object) {
    auto *self = static_cast<CrystalGCCleanupWrapper *>(object);
    if (self->bindgen_destroyed) return;
    self->bindgen_destroyed = true;
    self->~CrystalGCCleanupWrapper();
  }

  // Registers `bindgen_cleanup`, unless there's nothing to destroy.
  struct Finalizer {
    Finalizer(CrystalGCCleanupWrapper *self) {
      if (std::is_trivially_destructible<T>::value) return;
      void *base = GC_base(self);
      if (base == nullptr) return; // Not on the GC heap
      void *displacement = reinterpret_cast<void *>(reinterpret_cast<char *>(self) - static_cast<char *>(base));
      GC_register_finalizer_ignore_self(base, bindgen_cleanup, displacement, nullptr, nullptr);
    }
  } bindgen_finalizer{this};
};

/* The Crystal object which constructed the allocation *object* points into,
 * see `bindgen_set_crystal_object`, or null: also for a pointer to a secondary
 * base or a member object, unlike `bindgen_crystal_object`.
 */
static void *bindgen_crystal_object_of(const void *object) {
  BindgenGCObject *gc_object = bindgen_gc_object(object);
  return gc_object ? bindgen_reveal_crystal(gc_object) : nullptr;
}

/* What *object* stores to depend on *dependency*: its Crystal object if it has
 * one, which refers to the C++ object, so the GC keeps both: the C++ object
 * doesn't keep its Crystal object alive by itself, and the overrides of a
 * Crystal subclass live in the Crystal object.  Else the pointer itself.
 */
static void *bindgen_dependency(const void *dependency) {
  if (void *crystal = bindgen_crystal_object_of(dependency)) return crystal;
  return const_cast<void *>(dependency);
}

// Stores *dependencies* in *object*, replacing those it had.  Null pointers are
// left out.
static void bindgen_set_dependencies(BindgenGCObject *object, std::initializer_list<const void *> dependencies) {
  size_t count = 0;
  const void *last = nullptr;
  for (const void *dependency : dependencies) {
    if (dependency) {
      ++count;
      last = dependency;
    }
  }

  if (count <= 1) {
    object->bindgen_dependencies = last ? bindgen_dependency(last) : nullptr;
  } else {
    void **list = static_cast<void **>(GC_MALLOC(sizeof(void *) * count));
    void **slot = list;
    for (const void *dependency : dependencies) {
      if (dependency) *slot++ = bindgen_dependency(dependency);
    }
    object->bindgen_dependencies = list;
  }
}

/* Makes the GC destroy *object* before its *dependencies*: Objects it refers to
 * from memory the GC doesn't scan, like through a d-pointer, and uses in its
 * destructor, like an iterator unregistering from its container.  Stored in the
 * object, they stay alive as long as it does, and as the GC finalizes an object
 * before the objects it points to, they're finalized only after it.
 * Generated into the constructors configured in `depends_on:`.
 */
template <typename T>
CrystalGCCleanupWrapper<T> *bindgen_depends_on(CrystalGCCleanupWrapper<T> *object, std::initializer_list<const void *> dependencies) {
  bindgen_set_dependencies(object, dependencies);
  return object;
}

/* Same, for a method configured in `depends_on:`, called on *self* before the
 * method runs: The object depends on the *dependencies* from then on, instead
 * of those it had.  Does nothing for an object not constructed from Crystal,
 * which the GC doesn't finalize.
 */
static void bindgen_depends_on(const void *self, std::initializer_list<const void *> dependencies) {
  if (BindgenGCObject *object = bindgen_gc_object(self)) {
    bindgen_set_dependencies(object, dependencies);
  }
}

// Unions can't be inherited from, these are allocated as they are.  This
// doesn't run their destructor: bindgen uses `bindgen_gc_finalizer` instead.
template <typename T>
using CrystalGCWrapper = typename std::conditional<
  std::is_union<T>::value, T, CrystalGCCleanupWrapper<T>>::type;

template <typename T>
struct BindgenGCFinalizer {
  static void destroy(void *object) {
    static_cast<T *>(object)->~T();
  }

  // Destroys the object in the main thread only, like a
  // `CrystalGCCleanupWrapper`.
  static void GC_CALLBACK run(void *object, void *) {
    if (!bindgen_can_destroy()) {
      bindgen_defer_destruction(object, destroy);
      return;
    }

    bindgen_destroy_pending();
    destroy(object);
  }

  static GCCleanUpFunc get(std::true_type /* trivially destructible */) {
    return nullptr;
  }

  static GCCleanUpFunc get(std::false_type) {
    return &BindgenGCFinalizer<T>::run;
  }
};

/* Finalizer for a `T` that is allocated as it is, instead of being wrapped in
 * a `CrystalGCWrapper`: `new (UseGC, bindgen_gc_finalizer<T>()) T { ... }`.
 * Aggregates are allocated like this, as only `T` itself can be initialized
 * from a braced list without copying or moving it, and so are unions.  Returns
 * a null pointer if `T` doesn't need a finalizer.
 */
template <typename T>
GCCleanUpFunc bindgen_gc_finalizer() {
  return BindgenGCFinalizer<T>::get(std::is_trivially_destructible<T>());
}

/// A simple wrapper around a non-pointer type that allows a single
/// dereference operation.
template <typename T>
struct bg_deref {
  T data;

  template<typename... Args>
  bg_deref(Args&&... args) : data(std::forward<Args>(args)...) {}

  T operator*() && { return std::move(data); }

  // Allows passing the value straight on into a converter function.
  operator T() && { return std::move(data); }
};

/* Access to the key and value an iterator of an associative container points
 * at.  Qt's iterators offer `key()` and `value()`, which are preferred, those
 * of the standard library point at a `std::pair`.  Pass `0` as second
 * argument.
 */
template <typename It>
auto bindgen_iterator_key(const It &it, int) -> decltype(it.key()) {
  return it.key();
}

template <typename It>
auto bindgen_iterator_key(const It &it, long) -> decltype((it->first)) {
  return it->first;
}

template <typename It>
auto bindgen_iterator_value(const It &it, int) -> decltype(it.value()) {
  return it.value();
}

template <typename It>
auto bindgen_iterator_value(const It &it, long) -> decltype((it->second)) {
  return it->second;
}

/* Returns the value of `key` in the associative container `map`.  The caller
 * checks that the key exists, through the container's `count` method.  Unlike
 * `map.at(key)` this never throws, and unlike `map[key]` it doesn't require
 * the value type to be default constructible.
 */
template <typename M>
const typename M::mapped_type &bindgen_map_fetch(const M &map, const typename M::key_type &key) {
  auto it = map.find(key);
  if (it == map.end()) bindgen_fatal_panic("Key not found in associative container");
  return bindgen_iterator_value(it, 0);
}

/* Sets the value of `key` in the associative container `map`, replacing an
 * existing value.  `map[key] = value` would require the value type to be
 * default constructible, and `insert_or_assign` requires C++17.
 */
template <typename M>
void bindgen_map_store(M &map, const typename M::key_type &key, const typename M::mapped_type &value) {
  auto it = map.find(key);
  if (it != map.end()) {
    bindgen_iterator_value(it, 0) = value;
  } else {
    map.emplace(key, value);
  }
}

/* The members of a pair `P`, like `std::pair` or `QPair`, which are fields
 * and not methods.
 */
template <typename P>
const typename P::first_type &bindgen_pair_first(const P &pair) {
  return pair.first;
}

template <typename P>
const typename P::second_type &bindgen_pair_second(const P &pair) {
  return pair.second;
}

template <typename P>
void bindgen_pair_set(P &pair, const typename P::first_type &first, const typename P::second_type &second) {
  pair.first = first;
  pair.second = second;
}

/* Copy of all entries of an associative container `M`, taken at once.  The
 * entries are then accessed by index from Crystal, as C++ iterators can't be
 * passed to Crystal.  As it's a copy, changing the container while iterating
 * over the entries is safe.
 */
template <typename M>
struct BindgenMapEntries {
  typedef typename M::key_type key_type;
  typedef typename M::mapped_type mapped_type;

  std::vector<std::pair<key_type, mapped_type>> entries;

  BindgenMapEntries(const M &map) {
    entries.reserve(map.size());

    for (auto it = map.begin(); it != map.end(); ++it) {
      entries.emplace_back(bindgen_iterator_key(it, 0), bindgen_iterator_value(it, 0));
    }
  }

  int size() const { return static_cast<int>(entries.size()); }
  const key_type &key(int index) const { return entries[index].first; }
  const mapped_type &value(int index) const { return entries[index].second; }
};

/* A copy of the elements of the set `S` by index, for the wrapper's `#each`,
 * like `BindgenMapEntries` for an associative container.
 */
template <typename S>
struct BindgenSetElements {
  typedef typename S::value_type value_type;

  std::vector<value_type> elements;

  BindgenSetElements(const S &set) : elements(set.begin(), set.end()) { }

  int size() const { return static_cast<int>(elements.size()); }
  const value_type &at(int index) const { return elements[index]; }
};

#endif // __cplusplus
#endif // BINDGEN_HELPER_HPP
