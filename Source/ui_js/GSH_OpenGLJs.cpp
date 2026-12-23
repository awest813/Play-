#include "GSH_OpenGLJs.h"
#include <cstdio>
#include <cstdlib>
#include <emscripten.h>
#include <emscripten/threading.h>
#include <pthread.h>

namespace
{
	pthread_t g_thread = {};
	bool g_threadStarted = false;
	// The handler the thread serves. The thread sleeps on g_threadGo until
	// there is one.
	CGSH_OpenGLJs* g_handler = nullptr;
	int32 g_threadGo = 0;

	// Changes with each call sent to the handler.
	uint32 g_callSeq = 0;

	// Used only by the thread
	bool g_presented = false;
	bool g_done = false;
	uint32 g_observedCallSeq = 0;
}

// The thread's part of the pump below. Returns 1 if a picture was presented,
// 0 if there is nothing to do.
EMSCRIPTEN_KEEPALIVE extern "C" int gsThreadPump()
{
	for(;;)
	{
		while(g_handler->ServeCall())
		{
			if(g_done)
			{
				pthread_exit(nullptr);
			}
		}
		if(g_presented)
		{
			g_presented = false;
			return 1;
		}
		// Sample the seq, then look again. A call queued before the sample is
		// still pending; one queued after it changes the seq and the wait fails.
		uint32 seq = __atomic_load_n(&g_callSeq, __ATOMIC_SEQ_CST);
		if(!g_handler->ServeCall())
		{
			g_observedCallSeq = seq;
			return 0;
		}
		if(g_done)
		{
			pthread_exit(nullptr);
		}
	}
}

EMSCRIPTEN_KEEPALIVE extern "C" uint32* gsThreadWaitWord()
{
	return &g_callSeq;
}

EMSCRIPTEN_KEEPALIVE extern "C" uint32 gsThreadObservedSeq()
{
	return g_observedCallSeq;
}

static void* GsThreadProc(void*)
{
	emscripten_set_thread_name(pthread_self(), "GS Thread");
	while(__atomic_load_n(&g_threadGo, __ATOMIC_SEQ_CST) == 0)
	{
		emscripten_futex_wait(&g_threadGo, 0, 1000.0);
	}

	// Atomics.wait and a busy loop both keep this worker off the event loop,
	// and Chrome then never composites the OffscreenCanvas. Serve the calls
	// from a callback, and wait for the next one with Atomics.waitAsync.
	// Compare with == in EM_ASM: clang-format splits === into "== =".
	EM_ASM(
	    {
		    function pump()
		    {
			    for(;;)
			    {
				    var status;
				    try
				    {
					    status = Module._gsThreadPump();
				    }
				    catch(ex)
				    {
					    if(ex == "unwind")
					    {
						    return;
					    }
					    throw ex;
				    }
				    if(status == 1)
				    {
					    setTimeout(pump, 0);
					    return;
				    }
				    var word = Module._gsThreadWaitWord();
				    // The seq was sampled after the mailbox was observed empty.
				    var expected = Module._gsThreadObservedSeq() | 0;
				    try
				    {
					    var heap = new Int32Array(HEAP32.buffer);
					    var wait = Atomics.waitAsync(heap, word >>> 2, expected);
					    if(wait.async)
					    {
						    wait.value.then(pump, pump);
						    return;
					    }
				    }
				    catch(ex)
				    {
					    // The heap view was detached by a growth. Try again on a fresh view.
					    setTimeout(pump, 0);
					    return;
				    }
			    }
		    }
		    setTimeout(pump, 0);
	    });
	emscripten_unwind_to_js_event_loop();
}

void CGSH_OpenGLJs::PrepareThread()
{
	if(g_threadStarted)
	{
		return;
	}

	// Module.canvas is what "#canvas" means. The real lookup key is the element id.
	int found = EM_ASM_INT(
	    {
		    var canvas = document.querySelector(UTF8ToString($0));
		    if(!canvas)
		    {
			    return 0;
		    }
		    Module.canvas = canvas;
		    return 1;
	    },
	    CanvasTarget());
	if(!found)
	{
		printf("Failed to find GS canvas '%s'.\n", CanvasTarget());
		abort();
	}

	pthread_attr_t attr;
	pthread_attr_init(&attr);
	// The selector is stored by pointer until pthread_create returns.
	emscripten_pthread_attr_settransferredcanvases(&attr, CanvasTarget());
	int result = pthread_create(&g_thread, &attr, &GsThreadProc, nullptr);
	pthread_attr_destroy(&attr);
	if(result != 0)
	{
		printf("Failed to transfer the canvas to the GS thread (%d).\n", result);
		abort();
	}
	g_threadStarted = true;
}

CGSH_OpenGLJs::CGSH_OpenGLJs()
    : CGSH_OpenGL(GS_THREAD::HOST)
{
	if(!g_threadStarted || g_handler)
	{
		printf("There is no GS thread for the video handler.\n");
		abort();
	}
	SetCallNotification([]() {
		__atomic_fetch_add(&g_callSeq, 1, __ATOMIC_SEQ_CST);
		emscripten_futex_wake(&g_callSeq, 1);
	});
	g_handler = this;
	__atomic_store_n(&g_threadGo, 1, __ATOMIC_SEQ_CST);
	emscripten_futex_wake(&g_threadGo, 1);
}

CGSH_OpenGLJs::~CGSH_OpenGLJs()
{
	// The canvas went with the thread, so the page can't have another handler.
	SendGSCall([]() { g_done = true; });
	pthread_join(g_thread, nullptr);
}

CGSH_OpenGL::FactoryFunction CGSH_OpenGLJs::GetFactoryFunction()
{
	return []() { return new CGSH_OpenGLJs(); };
}

void CGSH_OpenGLJs::SetPresentationParams(const PRESENTATION_PARAMS& presentationParams)
{
	//The canvas belongs to the GS thread.
	SendGSCall([this, presentationParams]() {
		emscripten_set_canvas_element_size(CanvasTarget(), presentationParams.windowWidth, presentationParams.windowHeight);
		CGSH_OpenGL::SetPresentationParams(presentationParams);
	});
}

void CGSH_OpenGLJs::InitializeImpl()
{
	// This runs on the GS thread, which already owns the transferred canvas.
	// Explicit swap matches OffscreenCanvas: the page thread no longer presents
	// the frame when a proxied GL call returns.
	EmscriptenWebGLContextAttributes attr;
	emscripten_webgl_init_context_attributes(&attr);
	attr.majorVersion = 2;
	attr.minorVersion = 0;
	attr.alpha = false;
	attr.explicitSwapControl = true;
	attr.proxyContextToMainThread = EMSCRIPTEN_WEBGL_CONTEXT_PROXY_DISALLOW;
	attr.renderViaOffscreenBackBuffer = false;

	m_context = emscripten_webgl_create_context(CanvasTarget(), &attr);
	if(m_context <= 0)
	{
		printf("Failed to create a WebGL2 context on the GS thread.\n");
		abort();
	}

	EMSCRIPTEN_RESULT result = emscripten_webgl_make_context_current(m_context);
	if(result != EMSCRIPTEN_RESULT_SUCCESS)
	{
		printf("Failed to activate the GS WebGL context (%d).\n", result);
		abort();
	}

	CGSH_OpenGL::InitializeImpl();
}

void CGSH_OpenGLJs::ReleaseImpl()
{
	CGSH_OpenGL::ReleaseImpl();
	if(m_context != 0)
	{
		emscripten_webgl_make_context_current(0);
		emscripten_webgl_destroy_context(m_context);
		m_context = 0;
	}
}

void CGSH_OpenGLJs::PresentBackbuffer()
{
	// commit_frame is a no-op in Emscripten 4.0.1. Chrome shows an
	// OffscreenCanvas only while its worker is in the event loop, so the pump
	// yields after this.
	emscripten_webgl_commit_frame();
	g_presented = true;
}
