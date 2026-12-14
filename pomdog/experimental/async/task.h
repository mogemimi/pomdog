// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/export.h"
#include "pomdog/utility/assert.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::concurrency {

template <typename TResult>
class Task;

template <typename TResult>
class TaskCompletionSource;

template <>
class TaskCompletionSource<void>;

class ConcurrencyException final : public std::exception {
};

namespace detail {

template <typename T>
struct TaskResult final {
    T value;
};

template <>
struct TaskResult<void> final {
};

struct TaskImpl;

enum class TaskStatus : std::int8_t {
    Created,
    RanToCompletion,
    Rejected,
};

template <typename TResult>
class POMDOG_EXPORT TaskBody final
    : public std::enable_shared_from_this<TaskBody<TResult>> {
public:
    TaskResult<TResult> result;
    std::exception_ptr exceptionPointer;
    std::vector<std::function<void()>> continuations;
    std::mutex mutex;
    std::atomic<TaskStatus> status;

    friend class TaskCompletionSource<TResult>;

public:
    TaskBody(const TaskBody&) = delete;
    TaskBody& operator=(const TaskBody&) = delete;

    TaskBody()
        : status(TaskStatus::Created)
    {
    }

    [[nodiscard]] bool
    isDone() const noexcept
    {
        const auto s = status.load();
        return (s == TaskStatus::RanToCompletion) || (s == TaskStatus::Rejected);
    }

    void setResult(TaskResult<TResult>&& resultIn)
    {
        POMDOG_ASSERT(!this->isDone());
        status.store(TaskStatus::RanToCompletion);

        std::vector<std::function<void()>> swapped;
        {
            std::lock_guard<std::mutex> lock(mutex);
            result = std::forward<TaskResult<TResult>>(resultIn);
            std::swap(continuations, swapped);
        }
        for (auto& continuation : swapped) {
            continuation();
        }
    }

    void setException(const std::exception_ptr& exception)
    {
        POMDOG_ASSERT(!this->isDone());
        status.store(TaskStatus::Rejected);

        std::vector<std::function<void()>> swapped;
        {
            std::lock_guard<std::mutex> lock(mutex);
            exceptionPointer = exception;
            std::swap(continuations, swapped);
        }
        for (auto& continuation : swapped) {
            continuation();
        }
    }
};

namespace TypeTraitsImpl {

#if __cpp_lib_void_t < 201411
template <class...>
struct MakeVoid {
    using type = void;
};

template <class... T>
using void_t = typename MakeVoid<T...>::type;
#else
template <class... T>
using void_t = typename std::void_t<T...>;
#endif

template <class F, class = void_t<>>
struct ResultOf {
};

template <class Functor>
struct ResultOf<Functor, void_t<decltype(&Functor::operator())>>
    : ResultOf<decltype(&Functor::operator())> {
};

template <class Result, class T, class... Args>
struct ResultOf<Result (T::*)(Args...)> {
    using Type = Result;
};

template <class Result, class T, class... Args>
struct ResultOf<Result (T::*)(Args...) const> {
    using Type = Result;
};

template <class Result, class... Args>
struct ResultOf<Result (*)(Args...)> {
    using Type = Result;
};

template <class F, class = void_t<>>
struct ArgOf {
};

template <class Functor>
struct ArgOf<Functor, void_t<decltype(&Functor::operator())>>
    : ArgOf<decltype(&Functor::operator())> {
};

template <class Result, class T, class Arg>
struct ArgOf<Result (T::*)(Arg)> {
    using Type = Arg;
};

template <class Result, class T, class Arg>
struct ArgOf<Result (T::*)(Arg) const> {
    using Type = Arg;
};

template <class Result, class Arg>
struct ArgOf<Result (*)(Arg)> {
    using Type = Arg;
};

} // namespace TypeTraitsImpl

template <typename Function>
using ResultOf = typename TypeTraitsImpl::ResultOf<Function>::Type;

template <typename Function>
using ArgumentOf = std::remove_const_t<std::remove_reference_t<typename TypeTraitsImpl::ArgOf<Function>::Type>>;

template <typename T, typename U>
using IsSame = typename std::enable_if<
    std::is_same<T, U>::value, std::nullptr_t>::type;

template <typename T>
struct TaskTypeTraits {
    using ResultType = T;
};

template <typename T>
struct TaskTypeTraits<Task<T>> {
    using ResultType = T;
};

template <typename TFunction>
using TaskResultOf = typename TaskTypeTraits<ResultOf<TFunction>>::ResultType;

} // namespace detail

template <typename TResult>
class POMDOG_EXPORT TaskCompletionSource final {
private:
    template <typename T>
    friend class Task;

    std::shared_ptr<detail::TaskBody<TResult>> body;

public:
    TaskCompletionSource()
        : body(std::make_shared<detail::TaskBody<TResult>>())
    {
    }

    void setResult(const TResult& result) const
    {
        POMDOG_ASSERT(body);
        detail::TaskResult<TResult> wrapper;
        wrapper.value = result;
        body->setResult(std::move(wrapper));
    }

    void setException(const std::exception_ptr& exception) const
    {
        POMDOG_ASSERT(body);
        body->setException(exception);
    }
};

template <>
class POMDOG_EXPORT TaskCompletionSource<void> final {
private:
    template <typename T>
    friend class Task;

    std::shared_ptr<detail::TaskBody<void>> body;

public:
    TaskCompletionSource()
        : body(std::make_shared<detail::TaskBody<void>>())
    {
    }

    void setResult() const
    {
        POMDOG_ASSERT(body);
        detail::TaskResult<void> wrapper;
        body->setResult(std::move(wrapper));
    }

    void setException(const std::exception_ptr& exception) const
    {
        POMDOG_ASSERT(body);
        body->setException(exception);
    }
};

template <typename TResult>
class POMDOG_EXPORT Task final {
private:
    friend struct detail::TaskImpl;

    std::shared_ptr<detail::TaskBody<TResult>> body;

public:
    Task()
        : body(std::make_shared<detail::TaskBody<TResult>>())
    {
    }

    explicit Task(const TaskCompletionSource<TResult>& tcs)
        : body(tcs.body)
    {
        POMDOG_ASSERT(body);
    }

    template <typename TFunction>
    auto then(const TFunction& continuation) const
        -> Task<detail::TaskResultOf<TFunction>>;

    template <typename TFunction>
    Task<void> Catch(const TFunction& func) const;

    template <typename TFunction>
    auto continueWith(const TFunction& continuation) const
        -> Task<detail::TaskResultOf<TFunction>>;

    bool isDone() const
    {
        POMDOG_ASSERT(body);
        return body->isDone();
    }

    bool isRejected() const
    {
        POMDOG_ASSERT(body);
        return body->status.load() == detail::TaskStatus::Rejected;
    }
};

namespace detail {

template <typename TFunction, typename TResult>
[[nodiscard]] POMDOG_EXPORT auto
innerGetTask(
    const TFunction& continuation,
    const TaskResult<TResult>& result) -> decltype(continuation(result.value))
{
    return continuation(result.value);
}

template <typename TFunction>
[[nodiscard]] POMDOG_EXPORT auto
innerGetTask(
    const TFunction& continuation,
    const TaskResult<void>&) -> decltype(continuation())
{
    return continuation();
}

struct POMDOG_EXPORT TaskImpl final {
    template <typename T, typename Func>
    static void scheduleContinuation(const Task<T>& task, Func&& continuation)
    {
        if (task.isDone()) {
            continuation();
        }
        else {
            std::lock_guard<std::mutex> lock(task.body->mutex);
            task.body->continuations.push_back(std::forward<Func>(continuation));
        }
    }

    template <typename TResult>
    static void innerSetResult(
        const TaskCompletionSource<TResult>& tcs,
        const TaskResult<TResult>& result)
    {
        tcs.setResult(result.value);
    }

    static void innerSetResult(
        const TaskCompletionSource<void>& tcs,
        const TaskResult<void>&);

    template <typename TFunction, typename TResult>
    static void innerInvoke(
        const TFunction& func,
        const TaskCompletionSource<TResult>& tcs,
        IsSame<ResultOf<TFunction>, TResult> = nullptr)
    {
        tcs.setResult(func());
    }

    template <typename TFunction>
    static void innerInvoke(
        const TFunction& func,
        const TaskCompletionSource<void>& tcs,
        IsSame<ResultOf<TFunction>, void> = nullptr)
    {
        func();
        tcs.setResult();
    }

    template <typename TFunction, typename TResult>
    static void innerInvoke(
        const TFunction& func,
        const TaskCompletionSource<TResult>& tcs,
        IsSame<ResultOf<TFunction>, Task<TResult>> = nullptr)
    {
        auto task = func();

        scheduleContinuation(task, [antecedent = task.body, tcs] {
            if (antecedent->exceptionPointer) {
                tcs.setException(antecedent->exceptionPointer);
                return;
            }
            InnerSetResult(tcs, antecedent->result);
        });
    }

    template <typename TFunction, typename TResult, typename TContinuationResult>
    static void innerInvokeContinuation(
        const TFunction& continuation,
        const TaskCompletionSource<TContinuationResult>& tcs,
        const TaskResult<TResult>& result,
        IsSame<ResultOf<TFunction>, TContinuationResult> = nullptr)
    {
        tcs.setResult(continuation(result.value));
    }

    template <typename TFunction, typename TResult>
    static void innerInvokeContinuation(
        const TFunction& continuation,
        const TaskCompletionSource<void>& tcs,
        const TaskResult<TResult>& result,
        IsSame<ResultOf<TFunction>, void> = nullptr)
    {
        continuation(result.value);
        tcs.setResult();
    }

    template <typename TFunction, typename TContinuationResult>
    static void innerInvokeContinuation(
        const TFunction& continuation,
        const TaskCompletionSource<TContinuationResult>& tcs,
        const TaskResult<void>&,
        IsSame<ResultOf<TFunction>, TContinuationResult> = nullptr)
    {
        tcs.setResult(continuation());
    }

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4702)
#endif
    template <typename TFunction>
    static void innerInvokeContinuation(
        const TFunction& continuation,
        const TaskCompletionSource<void>& tcs,
        const TaskResult<void>&,
        IsSame<ResultOf<TFunction>, void> = nullptr)
    {
        continuation();
        tcs.setResult();
    }
#ifdef _MSC_VER
#pragma warning(pop)
#endif

    template <typename TFunction, typename TResult, typename TContinuationResult>
    static void innerInvokeContinuation(
        const TFunction& continuation,
        const TaskCompletionSource<TContinuationResult>& tcs,
        const TaskResult<TResult>& result,
        IsSame<ResultOf<TFunction>, Task<TContinuationResult>> = nullptr)
    {
        auto task = innerGetTask(continuation, result);

        scheduleContinuation(task, [antecedent = task.body, tcs] {
            if (antecedent->exceptionPointer) {
                tcs.setException(antecedent->exceptionPointer);
                return;
            }
            innerSetResult(tcs, antecedent->result);
        });
    }

    template <typename TFunction, typename TResult, typename TContinuationResult>
    static void innerInvokeContinuationWithTask(
        const TFunction& continuation,
        const TaskCompletionSource<TContinuationResult>& tcs,
        const TaskBody<TResult>& task,
        IsSame<ResultOf<TFunction>, TContinuationResult> = nullptr)
    {
        tcs.setResult(continuation(task));
    }

    template <typename TFunction, typename TResult>
    static void innerInvokeContinuationWithTask(
        const TFunction& continuation,
        const TaskCompletionSource<void>& tcs,
        const Task<TResult>& task,
        IsSame<ResultOf<TFunction>, void> = nullptr)
    {
        continuation(task);
        tcs.setResult();
    }

    template <typename T>
    static const TaskResult<T>& getResult(const Task<T>& task)
    {
        return task.body->result;
    }

    template <typename T>
    static const std::exception_ptr& getExceptionPointer(const Task<T>& task)
    {
        return task.body->exceptionPointer;
    }
};

template <typename TException>
struct POMDOG_EXPORT InnerHandleException final {
    template <typename Function>
    static void perform(const std::exception_ptr& exception, const Function& onRejection)
    {
        try {
            if (exception) {
                std::rethrow_exception(exception);
            }
        }
        catch (const TException& ex) {
            onRejection(ex);
        }
        catch (...) {
        }
    }
};

template <>
struct POMDOG_EXPORT InnerHandleException<std::exception_ptr> final {
    template <typename Function>
    static void perform(const std::exception_ptr& exception, const Function& onRejection)
    {
        if (exception) {
            onRejection(exception);
        }
    }
};

} // namespace detail

template <typename TResult>
template <typename TFunction>
auto Task<TResult>::then(const TFunction& continuation) const
    -> Task<detail::TaskResultOf<TFunction>>
{
    POMDOG_ASSERT(body);

    using TContinuationResult = detail::TaskResultOf<TFunction>;
    TaskCompletionSource<TContinuationResult> tcs;

    detail::TaskImpl::scheduleContinuation(
        *this,
        [antecedent = body, continuation, tcs] {
            POMDOG_ASSERT(antecedent);
            POMDOG_ASSERT(antecedent->isDone());
            if (antecedent->exceptionPointer) {
                tcs.setException(antecedent->exceptionPointer);
                return;
            }
            try {
                detail::TaskImpl::innerInvokeContinuation(
                    continuation, tcs, antecedent->result);
            }
            catch (...) {
                tcs.setException(std::current_exception());
            }
        });

    Task<TContinuationResult> task(std::move(tcs));
    return task;
}

template <typename TResult>
template <typename TFunction>
Task<void> Task<TResult>::Catch(const TFunction& func) const
{
    POMDOG_ASSERT(body);

    using TException = detail::ArgumentOf<TFunction>;
    TaskCompletionSource<void> tcs;

    detail::TaskImpl::scheduleContinuation(
        *this,
        [antecedent = body, onRejection = func, tcs] {
            POMDOG_ASSERT(antecedent);
            POMDOG_ASSERT(antecedent->isDone());
            detail::InnerHandleException<TException>::perform(
                antecedent->exceptionPointer, onRejection);
            tcs.setResult();
        });

    Task<void> task(std::move(tcs));
    return task;
}

template <typename TResult>
template <typename TFunction>
auto Task<TResult>::continueWith(const TFunction& continuation) const
    -> Task<detail::TaskResultOf<TFunction>>
{
    POMDOG_ASSERT(body);

    using TContinuationResult = detail::TaskResultOf<TFunction>;
    TaskCompletionSource<TContinuationResult> tcs;

    detail::TaskImpl::scheduleContinuation(
        *this,
        [antecedent = *this, continuation, tcs] {
            POMDOG_ASSERT(antecedent.body);
            POMDOG_ASSERT(antecedent.body->isDone());
            try {
                detail::TaskImpl::innerInvokeContinuationWithTask(
                    continuation, tcs, antecedent);
            }
            catch (...) {
                tcs.setException(std::current_exception());
            }
        });

    Task<TContinuationResult> task(std::move(tcs));
    return task;
}

template <typename TResult, typename TFunction>
[[nodiscard]] POMDOG_EXPORT auto
createTask(const TFunction& func) -> Task<TResult>
{
    TaskCompletionSource<TResult> tcs;
    func(tcs);
    Task<TResult> task(std::move(tcs));
    return task;
}

template <typename TResult>
[[nodiscard]] POMDOG_EXPORT Task<TResult>
fromResult(TResult&& result)
{
    static_assert(!std::is_reference<TResult>::value, "");
    TaskCompletionSource<TResult> tcs;
    tcs.setResult(std::forward<TResult>(result));
    Task<TResult> task(std::move(tcs));
    return task;
}

namespace detail {

struct WhenAnyPromise final {
    std::atomic_bool isAnyTaskComplete;
};

template <typename TResult>
struct WhenAllPromise final {
    std::mutex mutex;
    int count;
    bool isRejected;
    std::vector<TResult> results;
};

template <>
struct WhenAllPromise<void> final {
    std::mutex mutex;
    int count;
    bool isRejected;
};

template <typename TResult>
struct POMDOG_EXPORT TaskFromDefaultResult final {
    static Task<TResult> perform()
    {
        return fromResult<TResult>({});
    }
};

template <>
struct POMDOG_EXPORT TaskFromDefaultResult<void> final {
    static Task<void> perform();
};

template <typename TResult>
[[nodiscard]] POMDOG_EXPORT Task<std::vector<TResult>>
whenAllImpl(const std::vector<Task<TResult>>& tasks)
{
    if (tasks.empty()) {
        return fromResult<std::vector<TResult>>({});
    }

    POMDOG_ASSERT(!tasks.empty());

    TaskCompletionSource<std::vector<TResult>> tcs;
    auto whenAllPromise = std::make_shared<detail::WhenAllPromise<TResult>>();
    whenAllPromise->count = static_cast<int>(tasks.size());
    whenAllPromise->isRejected = false;

    for (auto& task : tasks) {
        task.continueWith([tcs, whenAllPromise](const Task<TResult>& t) {
            std::lock_guard<std::mutex> lock(whenAllPromise->mutex);
            if (whenAllPromise->isRejected) {
                return;
            }
            if (t.isRejected()) {
                whenAllPromise->isRejected = true;
                tcs.setException(TaskImpl::getExceptionPointer(t));
            }
            else {
                const auto& result = TaskImpl::getResult(t).value;
                whenAllPromise->results.push_back(result);
                --whenAllPromise->count;
                POMDOG_ASSERT(whenAllPromise->count >= 0);
                if (whenAllPromise->count <= 0) {
                    tcs.setResult(std::move(whenAllPromise->results));
                }
            }
        });
    }
    Task<std::vector<TResult>> task(std::move(tcs));
    return task;
}

[[nodiscard]] POMDOG_EXPORT Task<void>
whenAllImpl(const std::vector<Task<void>>& tasks);

} // namespace detail

template <typename TResult>
[[nodiscard]] POMDOG_EXPORT Task<TResult>
whenAny(const std::vector<Task<TResult>>& tasks)
{
    if (tasks.empty()) {
        return detail::TaskFromDefaultResult<TResult>::perform();
    }

    POMDOG_ASSERT(!tasks.empty());

    TaskCompletionSource<TResult> tcs;
    auto whenAnyPromise = std::make_shared<detail::WhenAnyPromise>();
    whenAnyPromise->isAnyTaskComplete.store(false);

    for (auto& task : tasks) {
        task.continueWith([tcs, whenAnyPromise](const Task<TResult>& t) {
            if (whenAnyPromise->isAnyTaskComplete.exchange(true)) {
                return;
            }
            if (t.isRejected()) {
                tcs.setException(detail::TaskImpl::getExceptionPointer(t));
            }
            else {
                detail::TaskImpl::innerSetResult(tcs, detail::TaskImpl::getResult(t));
            }
        });
    }
    Task<TResult> task(std::move(tcs));
    return task;
}

template <typename TaskType>
[[nodiscard]] POMDOG_EXPORT auto
whenAll(const std::vector<TaskType>& tasks) -> decltype(detail::whenAllImpl(tasks))
{
    return detail::whenAllImpl(tasks);
}

} // namespace pomdog::concurrency
