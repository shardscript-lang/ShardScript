#include <shard/runtime/EventLoop.hpp>

#include <gmt/Allocator.hpp>
#include <gmt/Containers.hpp>

#if defined(__EMSCRIPTEN__)
	#include <algorithm>
	#include <chrono>
#else
	#include <uv.h>
	#include <algorithm>
#endif

using namespace shard;

#if defined(__EMSCRIPTEN__)

namespace
{
	struct TimerRequest
	{
		std::chrono::steady_clock::time_point deadline{};
		EventLoop::TimerCallback callback = nullptr;
		EventLoop::TimerCallback cancel = nullptr;
		void* context = nullptr;
		bool cancelled = false;
	};
}

namespace shard
{
	struct EventLoopImpl
	{
		gmt::vector<TimerRequest*> timers;
		bool stopped = false;
	};
}

EventLoop::EventLoop()
	: m_impl(static_cast<EventLoopImpl*>(gmt::mem_alloc(sizeof(EventLoopImpl))))
{
	new (m_impl) EventLoopImpl();
}

EventLoop::~EventLoop()
{
	for (TimerRequest* request : m_impl->timers)
	{
		if (request->cancel != nullptr)
			request->cancel(request->context);

		gmt::mem_free(request);
	}

	m_impl->~EventLoopImpl();
	gmt::mem_free(m_impl);
	m_impl = nullptr;
}

bool EventLoop::run_once(bool /*block*/)
{
	if (m_impl->stopped || m_impl->timers.empty())
		return false;

	const auto now = std::chrono::steady_clock::now();
	gmt::vector<TimerRequest*> ready;

	for (auto it = m_impl->timers.begin(); it != m_impl->timers.end(); )
	{
		TimerRequest* request = *it;
		if (request->deadline <= now)
		{
			ready.push_back(request);
			it = m_impl->timers.erase(it);
		}
		else
		{
			++it;
		}
	}

	for (TimerRequest* request : ready)
	{
		if (request->cancelled)
		{
			if (request->cancel != nullptr)
				request->cancel(request->context);
		}
		else if (request->callback != nullptr)
		{
			request->callback(request->context);
		}

		gmt::mem_free(request);
	}

	return !m_impl->timers.empty() && !m_impl->stopped;
}

bool EventLoop::is_alive() const
{
	return !m_impl->timers.empty() && !m_impl->stopped;
}

void EventLoop::stop()
{
	m_impl->stopped = true;
}

void* EventLoop::get_native_loop() const
{
	return nullptr;
}

void EventLoop::schedule_timer(std::uint64_t milliseconds, TimerCallback callback, void* context, TimerCallback cancel)
{
	auto* request = static_cast<TimerRequest*>(gmt::mem_alloc(sizeof(TimerRequest)));
	new (request) TimerRequest();

	request->deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
	request->callback = callback;
	request->cancel = cancel;
	request->context = context;

	m_impl->stopped = false;
	m_impl->timers.push_back(request);
}

#else

namespace
{
	struct TimerRequest
	{
		uv_timer_t handle{};
		EventLoop::TimerCallback callback = nullptr;
		EventLoop::TimerCallback cancel = nullptr;
		void* context = nullptr;
		bool cancelled = false;
		bool fired = false;
	};
}

namespace shard
{
	struct EventLoopImpl
	{
		uv_loop_t loop{};
		gmt::vector<TimerRequest*> timers;
	};
}

namespace
{
	void remove_timer(EventLoopImpl* owner, TimerRequest* request)
	{
		auto choice = std::find(owner->timers.begin(), owner->timers.end(), request);
		if (choice != owner->timers.end())
			owner->timers.erase(choice);
	}

	void timer_close_cb(uv_handle_t* handle)
	{
		auto* request = static_cast<TimerRequest*>(handle->data);
		auto* owner = static_cast<EventLoopImpl*>(handle->loop->data);
		remove_timer(owner, request);

		if (request->cancelled && !request->fired && request->cancel != nullptr)
			request->cancel(request->context);

		gmt::mem_free(request);
	}

	void timer_cb(uv_timer_t* handle)
	{
		auto* request = static_cast<TimerRequest*>(handle->data);

		// the handle is closed before the callback returns; completion only
		// queues work, so the loop never re-enters the VM here. Removing the
		// request from the live list first keeps the loop teardown from
		// cancelling a context the callback is about to release.
		request->fired = true;
		auto* owner = static_cast<EventLoopImpl*>(handle->loop->data);
		remove_timer(owner, request);

		uv_timer_stop(handle);
		uv_close(reinterpret_cast<uv_handle_t*>(handle), &timer_close_cb);

		if (!request->cancelled)
			request->callback(request->context);
	}
}

EventLoop::EventLoop()
	: m_impl(static_cast<EventLoopImpl*>(gmt::mem_alloc(sizeof(EventLoopImpl))))
{
	new (m_impl) EventLoopImpl();
	uv_loop_init(&m_impl->loop);
	m_impl->loop.data = m_impl;
}

EventLoop::~EventLoop()
{
	for (TimerRequest* request : m_impl->timers)
	{
		request->cancelled = true;
		uv_timer_stop(&request->handle);

		if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&request->handle)))
			uv_close(reinterpret_cast<uv_handle_t*>(&request->handle), &timer_close_cb);
	}

	uv_walk(&m_impl->loop, [](uv_handle_t* handle, void*)
	{
		if (!uv_is_closing(handle))
			uv_close(handle, nullptr);
	}, nullptr);

	// drain close callbacks and outstanding requests before releasing the loop
	uv_run(&m_impl->loop, UV_RUN_DEFAULT);
	uv_loop_close(&m_impl->loop);

	m_impl->~EventLoopImpl();
	gmt::mem_free(m_impl);
	m_impl = nullptr;
}

bool EventLoop::run_once(bool block)
{
	const uv_run_mode mode = block ? UV_RUN_ONCE : UV_RUN_NOWAIT;
	return uv_run(&m_impl->loop, mode) != 0;
}

bool EventLoop::is_alive() const
{
	return uv_loop_alive(&m_impl->loop) != 0;
}

void EventLoop::stop()
{
	uv_stop(&m_impl->loop);
}

void* EventLoop::get_native_loop() const
{
	return &m_impl->loop;
}

void EventLoop::schedule_timer(std::uint64_t milliseconds, TimerCallback callback, void* context, TimerCallback cancel)
{
	auto* request = static_cast<TimerRequest*>(gmt::mem_alloc(sizeof(TimerRequest)));
	new (request) TimerRequest();

	request->callback = callback;
	request->cancel = cancel;
	request->context = context;
	request->handle.data = request;

	uv_timer_init(&m_impl->loop, &request->handle);
	m_impl->timers.push_back(request);

	uv_timer_start(&request->handle, &timer_cb, milliseconds, 0);
}

#endif
