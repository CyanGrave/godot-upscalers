/**************************************************************************/
/*  Windows.h                                                             */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

#pragma once

// Only for Linux: the few functions of Windows that AMD's swap chain for frame generation uses, for threads, events and time.

#include <pthread.h>
#include <time.h>

#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

typedef uint32_t DWORD;
typedef uint64_t UINT64;
typedef void *LPVOID;
#define TRUE true
#define FALSE false
#define WINAPI
#define TEXT(m_text) m_text
#define INFINITE 0xFFFFFFFFu
#define THREAD_PRIORITY_HIGHEST 2

struct WindowsObject {
	virtual void wait() = 0;
	virtual ~WindowsObject() = default;
};
typedef WindowsObject *HANDLE;

// Lets one thread through for each time it is set. That is the only kind that AMD uses.
struct WindowsEvent final : WindowsObject {
	std::mutex mutex;
	std::condition_variable condition;
	bool is_set;

	explicit WindowsEvent(bool p_is_set) :
			is_set(p_is_set) {}

	void set() {
		{
			std::lock_guard<std::mutex> lock(mutex);
			is_set = true;
		}
		condition.notify_one();
	}
	void wait() override {
		std::unique_lock<std::mutex> lock(mutex);
		condition.wait(lock, [this] { return is_set; });
		is_set = false;
	}
};

struct WindowsThread final : WindowsObject {
	std::thread thread;

	WindowsThread(DWORD (*p_function)(LPVOID), LPVOID p_parameter) :
			thread(p_function, p_parameter) {}

	void wait() override {
		if (thread.joinable()) {
			thread.join();
		}
	}
	~WindowsThread() override {
		if (thread.joinable()) {
			thread.detach();
		}
	}
};

inline HANDLE CreateEvent(void *, bool, bool p_is_set, const char *) {
	return new WindowsEvent(p_is_set);
}
inline void SetEvent(HANDLE p_event) {
	static_cast<WindowsEvent *>(p_event)->set();
}
inline HANDLE CreateThread(void *, size_t, DWORD (*p_function)(LPVOID), LPVOID p_parameter, DWORD, DWORD *) {
	return new WindowsThread(p_function, p_parameter);
}
inline void WaitForSingleObject(HANDLE p_object, DWORD) {
	p_object->wait();
}
inline void CloseHandle(HANDLE p_object) {
	delete p_object;
}
// A higher priority needs special rights on Linux.
inline void SetThreadPriority(HANDLE, int) {}
inline void SetThreadDescription(HANDLE, const wchar_t *) {}

typedef pthread_mutex_t CRITICAL_SECTION;
inline void InitializeCriticalSection(CRITICAL_SECTION *r_section) {
	pthread_mutexattr_t attributes;
	pthread_mutexattr_init(&attributes);
	pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(r_section, &attributes);
	pthread_mutexattr_destroy(&attributes);
}
inline void DeleteCriticalSection(CRITICAL_SECTION *p_section) {
	pthread_mutex_destroy(p_section);
}
inline void EnterCriticalSection(CRITICAL_SECTION *p_section) {
	pthread_mutex_lock(p_section);
}
inline void LeaveCriticalSection(CRITICAL_SECTION *p_section) {
	pthread_mutex_unlock(p_section);
}

// Time in nanoseconds.
union LARGE_INTEGER {
	int64_t QuadPart;
};
inline void QueryPerformanceFrequency(LARGE_INTEGER *r_frequency) {
	r_frequency->QuadPart = 1000000000;
}
inline void QueryPerformanceCounter(LARGE_INTEGER *r_count) {
	timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	r_count->QuadPart = (int64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

// AMD's code asks for the time again and again until a picture is due. Sleeping until shortly before saves power, which the graphics chip of a handheld can use.
inline void sleep_until_shortly_before(int64_t p_count) {
	const int64_t until = p_count - 500000;
	if (until <= 0) {
		return;
	}
	const timespec time = { (time_t)(until / 1000000000), (long)(until % 1000000000) };
	while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &time, nullptr) == EINTR) {
	}
}

// Vulkan only declares these two for Windows. Nothing fills them in here.
struct VkSurfaceFullScreenExclusiveInfoEXT {
	VkStructureType sType;
	void *pNext;
};
struct VkSurfaceFullScreenExclusiveWin32InfoEXT {
	VkStructureType sType;
	const void *pNext;
};
