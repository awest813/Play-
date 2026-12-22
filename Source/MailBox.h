#pragma once

#include <functional>
#include <deque>
#include <mutex>
#include <condition_variable>
#include <future>
#include <atomic>

class CMailBox
{
public:
	virtual ~CMailBox() = default;

	typedef std::function<void()> FunctionType;

	void SendCall(const FunctionType&, bool = false);
	void SendCall(FunctionType&&);
	void FlushCalls();

	//Safe to call from any thread without holding the lock.
	bool IsPending() const;
	void ReceiveCall();
	void WaitForCall();
	void WaitForCall(unsigned int);

	//For a receiver that can't sleep in WaitForCall, because its thread has an
	//event loop to run. The sender's thread calls this after each call is
	//queued. Set it before the first call.
	void SetCallNotification(FunctionType);

private:
	void SignalWaiters();
	struct MESSAGE
	{
		MESSAGE() = default;

		MESSAGE(MESSAGE&&) = default;
		MESSAGE(const MESSAGE&) = delete;

		MESSAGE& operator=(MESSAGE&&) = default;
		MESSAGE& operator=(const MESSAGE&) = delete;

		FunctionType function;
		std::unique_ptr<std::promise<void>> promise;
	};

	typedef std::deque<MESSAGE> FunctionCallQueue;

	FunctionCallQueue m_calls;
	//Mirrors m_calls.size(), so IsPending() can be read without the lock.
	std::atomic<size_t> m_pendingCount = 0;
	std::mutex m_callMutex;
	std::condition_variable m_waitCondition;
	FunctionType m_callNotification;
};
