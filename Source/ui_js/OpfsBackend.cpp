//Emscripten's OPFS backend, built here to fix its start.
//
//emscripten::ProxyWorker starts its thread before it initializes the members
//that the thread says it has started with. When the thread is quick, that's
//lost, and wasmfs_create_opfs_backend never returns: about one page in twenty
//never got ready. Seen in Emscripten 4.0.1. Since this defines the backend's
//functions, the linker doesn't take the ones in Emscripten's library.

#include <cassert>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <emscripten.h>
#include <emscripten/proxying.h>

//Emscripten's own headers and sources (see CMakeLists.txt)
#include "thread_utils.h"

namespace emscripten
{
	class StartedProxyWorker
	{
	public:
		StartedProxyWorker()
		{
			//Everything the thread uses exists by now.
			m_thread = std::thread([this]() {
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					m_started = true;
					m_startedCondition.notify_all();
				}
				_wasmfs_thread_utils_heartbeat(m_queue.queue);
				emscripten_exit_with_live_runtime();
			});
			std::unique_lock<std::mutex> lock(m_mutex);
			m_startedCondition.wait(lock, [this]() { return m_started; });
		}

		~StartedProxyWorker()
		{
			pthread_cancel(m_thread.native_handle());
			m_thread.join();
		}

		void operator()(const std::function<void()>& func)
		{
			m_queue.proxySync(m_thread.native_handle(), func);
		}

		void operator()(const std::function<void(ProxyingQueue::ProxyingCtx)>& func)
		{
			m_queue.proxySyncWithCtx(m_thread.native_handle(), func);
		}

	private:
		ProxyingQueue m_queue;
		bool m_started = false;
		std::mutex m_mutex;
		std::condition_variable m_startedCondition;
		std::thread m_thread;
	};
}

#define ProxyWorker StartedProxyWorker
#include "backends/opfs_backend.cpp"
