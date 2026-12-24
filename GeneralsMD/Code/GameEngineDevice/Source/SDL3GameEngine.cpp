/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
*/

#include "SDL3GameEngine.h"

#if defined(SAGE_USE_SDL3)

#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(__ANDROID__)
#include <atomic>
#endif
#if defined(_WIN32)
// TheSuperHackers @build bobtista 08/06/2026 strings.h is POSIX; MSVC has no such header.
// strcasecmp lives in <string.h> as _stricmp on Windows.
#include <string.h>
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

#include "Common/AudioRequest.h"
#include "Common/Debug.h"
#include "Common/GameAudio.h"
#include "Common/GlobalData.h"
#include "Common/MessageStream.h"
#include "WWLib/GgcRuntimeFlags.h"
#include "GameClient/Display.h"
#include "GameClient/Gadget.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/HeaderTemplate.h"
#include "GameClient/InGameUI.h"
#include "GameClient/Keyboard.h"
#include "GameClient/Mouse.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/Shell.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/LANAPICallbacks.h"
#include "GameNetwork/NetworkInterface.h"
#if defined(RTS_HAS_MODERN_MEDIA)
#include "OpenALAudioDevice/MediaBackend.h"
#include "OpenALAudioDevice/OpenALAudioManager.h"
#endif
#if defined(RTS_HAS_LEGACY_MEDIA)
#include "MilesAudioDevice/MilesAudioManager.h"
#endif
#if defined(GENONLINE)
#include "../GenOnlineInit.h"
#endif
#include "SDL3Device/GameClient/SDL3Keyboard.h"
#include "SDL3Device/GameClient/SDL3Mouse.h"
#include "Common/BIGFileSystem.h"
#include "StdDevice/Common/StdLocalFileSystem.h"
#if defined(_WIN32)
#include "Win32Device/Common/Win32LocalFileSystem.h"
#endif
#include "W3DDevice/Common/W3DFunctionLexicon.h"
#include "W3DDevice/Common/W3DModuleFactory.h"
#include "W3DDevice/Common/W3DRadar.h"
#include "W3DDevice/Common/W3DThingFactory.h"
#include "W3DDevice/GameClient/W3DGameClient.h"
#include "W3DDevice/GameClient/W3DParticleSys.h"
#include "W3DDevice/GameLogic/W3DGameLogic.h"
#include "WW3D2/Renderer.h"

extern Mouse *TheMouse;
extern Keyboard *TheKeyboard;

#if defined(__ANDROID__)
extern "C" void GenOnlineAndroidDiag(const char *fmt, ...);
#endif

#if defined(__ANDROID__)
static std::atomic<bool> s_androidBackgrounded{false};

// GenOnline @feature arcticdolphin 23/12/2026 Android tears down the native surface in the background and reports it through events outside the poll loop.
static bool SDLCALL androidLifecycleWatcher(void *userdata, SDL_Event *event)
{
	(void)userdata;
	if (event != nullptr)
	{
		if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND || event->type == SDL_EVENT_DID_ENTER_BACKGROUND)
		{
			s_androidBackgrounded.store(true);
		}
		else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND)
		{
			s_androidBackgrounded.store(false);
		}
	}
	return true;
}

namespace
{
struct AndroidTouchFinger
{
	SDL_FingerID id = 0;
	float x = 0.0f;
	float y = 0.0f;
	bool active = false;
};

struct AndroidTouchGesture
{
	AndroidTouchFinger fingers[2];
	Int count = 0;
	Uint32 windowID = 0;
	float pressX = 0.0f;
	float pressY = 0.0f;
	float lastX = 0.0f;
	float lastY = 0.0f;
	float scrollAccum = 0.0f;
	float dualStartX = 0.0f;
	float dualStartY = 0.0f;
	float dualLastX = 0.0f;
	float dualLastY = 0.0f;
	bool singleMoved = false;
	bool singleLeftDown = false;
	bool singleRightDown = false;
	bool singleSuppressed = false;
	bool dualMoved = false;
	bool dualLeftDown = false;
	bool dualRightDown = false;
	Uint64 lastTapTicks = 0;
	float lastTapX = 0.0f;
	float lastTapY = 0.0f;
	Int tapClicks = 0;
};

AndroidTouchGesture s_androidTouch;

SDL3Mouse *androidTouchMouse()
{
	if (TheMouse == nullptr || (TheGlobalData != nullptr && TheGlobalData->m_headless))
		return nullptr;
	return static_cast<SDL3Mouse *>(TheMouse);
}

void androidTouchEmitMotion(float x, float y)
{
	SDL3Mouse *mouse = androidTouchMouse();
	if (mouse == nullptr)
		return;
	SDL_MouseMotionEvent motion{};
	motion.type = SDL_EVENT_MOUSE_MOTION;
	motion.timestamp = SDL_GetTicksNS();
	motion.windowID = s_androidTouch.windowID;
	motion.which = 0;
	motion.x = x;
	motion.y = y;
	mouse->addSDL3MotionEvent(motion);
}

void androidTouchEmitButton(Uint8 button, bool down, Int clicks, float x, float y)
{
	SDL3Mouse *mouse = androidTouchMouse();
	if (mouse == nullptr)
		return;
	SDL_MouseButtonEvent press{};
	press.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
	press.timestamp = SDL_GetTicksNS();
	press.windowID = s_androidTouch.windowID;
	press.which = 0;
	press.button = button;
	press.down = down;
	press.clicks = static_cast<Uint8>(clicks);
	press.x = x;
	press.y = y;
	mouse->addSDL3ButtonEvent(press);
}

void androidTouchEmitWheel(Sint32 notch, float x, float y)
{
	SDL3Mouse *mouse = androidTouchMouse();
	if (mouse == nullptr)
		return;
	SDL_MouseWheelEvent wheel{};
	wheel.type = SDL_EVENT_MOUSE_WHEEL;
	wheel.timestamp = SDL_GetTicksNS();
	wheel.windowID = s_androidTouch.windowID;
	wheel.which = 0;
	wheel.x = 0.0f;
	wheel.y = static_cast<float>(notch);
	wheel.mouse_x = x;
	wheel.mouse_y = y;
	wheel.direction = SDL_MOUSEWHEEL_NORMAL;
	mouse->addSDL3WheelEvent(wheel);
}

void androidTouchMapFinger(const SDL_TouchFingerEvent &event, float *x, float *y)
{
	SDL_Window *window = SDL_GetWindowFromID(event.windowID);
	if (window == nullptr)
		window = TheSDL3Window;
	int width = 0;
	int height = 0;
	if (window != nullptr)
		SDL_GetWindowSize(window, &width, &height);
	if (width <= 0)
		width = 1280;
	if (height <= 0)
		height = 720;
	s_androidTouch.windowID = window != nullptr ? SDL_GetWindowID(window) : event.windowID;
	*x = event.x * static_cast<float>(width);
	*y = event.y * static_cast<float>(height);
}

float androidTouchThreshold()
{
	return 16.0f;
}

void androidTouchTap(float x, float y)
{
	Uint64 now = SDL_GetTicks();
	float dx = x - s_androidTouch.lastTapX;
	float dy = y - s_androidTouch.lastTapY;
	if (now - s_androidTouch.lastTapTicks <= 400 && dx * dx + dy * dy <= 64.0f * 64.0f)
		++s_androidTouch.tapClicks;
	else
		s_androidTouch.tapClicks = 1;
	s_androidTouch.lastTapTicks = now;
	s_androidTouch.lastTapX = x;
	s_androidTouch.lastTapY = y;
	androidTouchEmitMotion(x, y);
	androidTouchEmitButton(SDL_BUTTON_LEFT, true, s_androidTouch.tapClicks, x, y);
	androidTouchEmitButton(SDL_BUTTON_LEFT, false, 1, x, y);
}

void androidTouchDown(const SDL_TouchFingerEvent &event)
{
	float x = 0.0f;
	float y = 0.0f;
	androidTouchMapFinger(event, &x, &y);
	if (s_androidTouch.count == 0)
	{
		s_androidTouch.fingers[0] = { event.fingerID, x, y, true };
		s_androidTouch.count = 1;
		s_androidTouch.pressX = s_androidTouch.lastX = x;
		s_androidTouch.pressY = s_androidTouch.lastY = y;
		s_androidTouch.scrollAccum = 0.0f;
		s_androidTouch.singleMoved = false;
		s_androidTouch.singleLeftDown = false;
		s_androidTouch.singleRightDown = false;
		s_androidTouch.singleSuppressed = false;
		s_androidTouch.dualMoved = false;
		s_androidTouch.dualLeftDown = false;
		s_androidTouch.dualRightDown = false;
		androidTouchEmitMotion(x, y);
		return;
	}
	if (s_androidTouch.count == 1)
	{
		if (s_androidTouch.fingers[0].id == event.fingerID)
			return;
		if (s_androidTouch.singleLeftDown)
		{
			androidTouchEmitButton(SDL_BUTTON_LEFT, false, 1, s_androidTouch.fingers[0].x, s_androidTouch.fingers[0].y);
			s_androidTouch.singleLeftDown = false;
		}
		if (s_androidTouch.singleRightDown)
		{
			androidTouchEmitButton(SDL_BUTTON_RIGHT, false, 1, s_androidTouch.fingers[0].x, s_androidTouch.fingers[0].y);
			s_androidTouch.singleRightDown = false;
		}
		s_androidTouch.fingers[1] = { event.fingerID, x, y, true };
		s_androidTouch.count = 2;
		s_androidTouch.singleSuppressed = true;
		float centerX = (s_androidTouch.fingers[0].x + s_androidTouch.fingers[1].x) * 0.5f;
		float centerY = (s_androidTouch.fingers[0].y + s_androidTouch.fingers[1].y) * 0.5f;
		s_androidTouch.dualStartX = s_androidTouch.dualLastX = centerX;
		s_androidTouch.dualStartY = s_androidTouch.dualLastY = centerY;
		s_androidTouch.dualMoved = false;
		s_androidTouch.dualLeftDown = false;
		s_androidTouch.dualRightDown = false;
		const bool shellActive = TheShell != nullptr && TheShell->isShellActive();
		if (shellActive)
		{
			androidTouchEmitMotion(centerX, centerY);
			androidTouchEmitButton(SDL_BUTTON_RIGHT, true, 1, centerX, centerY);
			s_androidTouch.dualRightDown = true;
		}
	}
}

void androidTouchMotion(const SDL_TouchFingerEvent &event)
{
	float x = 0.0f;
	float y = 0.0f;
	androidTouchMapFinger(event, &x, &y);
	Int index = -1;
	for (Int i = 0; i < s_androidTouch.count; ++i)
	{
		if (s_androidTouch.fingers[i].id == event.fingerID)
		{
			index = i;
			break;
		}
	}
	if (index < 0)
		return;
	s_androidTouch.fingers[index].x = x;
	s_androidTouch.fingers[index].y = y;

	const bool shellActive = TheShell != nullptr && TheShell->isShellActive();

	if (s_androidTouch.count == 2)
	{
		float centerX = (s_androidTouch.fingers[0].x + s_androidTouch.fingers[1].x) * 0.5f;
		float centerY = (s_androidTouch.fingers[0].y + s_androidTouch.fingers[1].y) * 0.5f;
		float dx = centerX - s_androidTouch.dualStartX;
		float dy = centerY - s_androidTouch.dualStartY;
		float threshold = androidTouchThreshold();
		if (!s_androidTouch.dualMoved && dx * dx + dy * dy > threshold * threshold)
		{
			s_androidTouch.dualMoved = true;
			if (!shellActive)
			{
				androidTouchEmitMotion(s_androidTouch.dualStartX, s_androidTouch.dualStartY);
				androidTouchEmitButton(SDL_BUTTON_LEFT, true, 1, s_androidTouch.dualStartX, s_androidTouch.dualStartY);
				s_androidTouch.dualLeftDown = true;
			}
		}
		s_androidTouch.dualLastX = centerX;
		s_androidTouch.dualLastY = centerY;
		if (shellActive || s_androidTouch.dualLeftDown)
			androidTouchEmitMotion(centerX, centerY);
		return;
	}

	if (s_androidTouch.count != 1 || s_androidTouch.singleSuppressed)
		return;

	float dx = x - s_androidTouch.pressX;
	float dy = y - s_androidTouch.pressY;
	float threshold = androidTouchThreshold();
	if (shellActive)
	{
		androidTouchEmitMotion(x, y);
		if (!s_androidTouch.singleMoved && dx * dx + dy * dy > threshold * threshold)
		{
			s_androidTouch.singleMoved = true;
			s_androidTouch.scrollAccum = 0.0f;
		}
		if (s_androidTouch.singleMoved)
		{
			s_androidTouch.scrollAccum += s_androidTouch.lastY - y;
			float step = 42.0f;
			while (s_androidTouch.scrollAccum >= step)
			{
				androidTouchEmitWheel(-1, x, y);
				s_androidTouch.scrollAccum -= step;
			}
			while (s_androidTouch.scrollAccum <= -step)
			{
				androidTouchEmitWheel(1, x, y);
				s_androidTouch.scrollAccum += step;
			}
		}
		s_androidTouch.lastX = x;
		s_androidTouch.lastY = y;
		return;
	}

	if (!s_androidTouch.singleMoved && dx * dx + dy * dy > threshold * threshold)
	{
		s_androidTouch.singleMoved = true;
		androidTouchEmitMotion(s_androidTouch.pressX, s_androidTouch.pressY);
		androidTouchEmitButton(SDL_BUTTON_RIGHT, true, 1, s_androidTouch.pressX, s_androidTouch.pressY);
		s_androidTouch.singleRightDown = true;
	}
	if (s_androidTouch.singleMoved)
		androidTouchEmitMotion(x, y);
	s_androidTouch.lastX = x;
	s_androidTouch.lastY = y;
}

void androidTouchUp(const SDL_TouchFingerEvent &event, bool canceled)
{
	float x = 0.0f;
	float y = 0.0f;
	androidTouchMapFinger(event, &x, &y);
	Int index = -1;
	for (Int i = 0; i < s_androidTouch.count; ++i)
	{
		if (s_androidTouch.fingers[i].id == event.fingerID)
		{
			index = i;
			break;
		}
	}
	if (index < 0)
		return;

	if (s_androidTouch.count == 2)
	{
		const bool shellActive = TheShell != nullptr && TheShell->isShellActive();
		if (s_androidTouch.dualRightDown)
		{
			androidTouchEmitMotion(s_androidTouch.dualLastX, s_androidTouch.dualLastY);
			androidTouchEmitButton(SDL_BUTTON_RIGHT, false, 1, s_androidTouch.dualLastX, s_androidTouch.dualLastY);
			s_androidTouch.dualRightDown = false;
		}
		if (s_androidTouch.dualLeftDown)
		{
			androidTouchEmitMotion(s_androidTouch.dualLastX, s_androidTouch.dualLastY);
			androidTouchEmitButton(SDL_BUTTON_LEFT, false, 1, s_androidTouch.dualLastX, s_androidTouch.dualLastY);
			s_androidTouch.dualLeftDown = false;
		}
		else if (!shellActive && !s_androidTouch.dualMoved && !canceled)
		{
			androidTouchEmitMotion(s_androidTouch.dualLastX, s_androidTouch.dualLastY);
			androidTouchEmitButton(SDL_BUTTON_RIGHT, true, 1, s_androidTouch.dualLastX, s_androidTouch.dualLastY);
			androidTouchEmitButton(SDL_BUTTON_RIGHT, false, 1, s_androidTouch.dualLastX, s_androidTouch.dualLastY);
		}
		if (index == 0)
			s_androidTouch.fingers[0] = s_androidTouch.fingers[1];
		s_androidTouch.fingers[1] = AndroidTouchFinger();
		s_androidTouch.count = 1;
		s_androidTouch.singleSuppressed = true;
		s_androidTouch.singleMoved = true;
		s_androidTouch.singleLeftDown = false;
		s_androidTouch.singleRightDown = false;
		return;
	}

	const bool suppressed = s_androidTouch.singleSuppressed;
	const bool leftDown = s_androidTouch.singleLeftDown;
	const bool rightDown = s_androidTouch.singleRightDown;
	const bool moved = s_androidTouch.singleMoved;
	s_androidTouch.count = 0;
	s_androidTouch.fingers[0] = AndroidTouchFinger();
	s_androidTouch.fingers[1] = AndroidTouchFinger();
	s_androidTouch.singleSuppressed = false;
	s_androidTouch.singleLeftDown = false;
	s_androidTouch.singleRightDown = false;
	s_androidTouch.singleMoved = false;
	if (suppressed)
		return;
	if (leftDown)
	{
		androidTouchEmitMotion(x, y);
		androidTouchEmitButton(SDL_BUTTON_LEFT, false, 1, x, y);
		return;
	}
	if (rightDown)
	{
		androidTouchEmitMotion(x, y);
		androidTouchEmitButton(SDL_BUTTON_RIGHT, false, 1, x, y);
		return;
	}
	if (!moved && !canceled)
		androidTouchTap(x, y);
}

void androidTouchHandle(const SDL_TouchFingerEvent &event)
{
	switch (event.type)
	{
		case SDL_EVENT_FINGER_DOWN:
			androidTouchDown(event);
			break;
		case SDL_EVENT_FINGER_MOTION:
			androidTouchMotion(event);
			break;
		case SDL_EVENT_FINGER_UP:
			androidTouchUp(event, false);
			break;
		case SDL_EVENT_FINGER_CANCELED:
			androidTouchUp(event, true);
			break;
		default:
			break;
	}
}
}
#endif

#if defined(GENONLINE)
// Same rules as Win32GameEngine::shouldKeepRunningInBackground.
static Bool shouldKeepRunningInBackground()
{
	if (TheNetwork != NULL || TheLAN != NULL)
	{
		return TRUE;
	}

	if (TheGameLogic != NULL)
	{
		if (TheGameLogic->isInMultiplayerGame())
		{
			return TRUE;
		}

		if (TheGameLogic->isInGame() && !TheGameLogic->isInShellGame())
		{
			return FALSE;
		}
	}

	if (GenOnlineServicesManager::GetInstance() != NULL)
	{
		return TRUE;
	}

	return FALSE;
}
#endif

SDL3GameEngine::SDL3GameEngine() :
	m_sdlWindow(NULL),
	m_textInputActive(false),
	m_layoutsNeedRebuild(false)
{
}

SDL3GameEngine::~SDL3GameEngine()
{
}

void SDL3GameEngine::init()
{
	m_sdlWindow = TheSDL3Window;
#if defined(__ANDROID__)
	GenOnlineAndroidDiag("SDL3GameEngine::init enter window=%p", m_sdlWindow);
	SDL_AddEventWatch(androidLifecycleWatcher, nullptr);
#endif
	GameEngine::init();
#if defined(__ANDROID__)
	GenOnlineAndroidDiag("SDL3GameEngine::init returned");
#endif
}

void SDL3GameEngine::reset()
{
	GameEngine::reset();
}

void SDL3GameEngine::update()
{
	pollSDL3Events();
#if defined(__ANDROID__)
	static bool s_loggedFirstUpdate = false;
	if (!s_loggedFirstUpdate)
	{
		s_loggedFirstUpdate = true;
		GenOnlineAndroidDiag("SDL3GameEngine::update first backgrounded=%d", s_androidBackgrounded.load() ? 1 : 0);
	}
	if (s_androidBackgrounded.load())
	{
		SDL_Delay(50);
		return;
	}
#endif
#if defined(__linux__)
	rebuildLayoutsWhenIdle();  // here and not in the event pump: the score screen and load screen pump events inside their own loops
#endif
	GameEngine::update();

	// TheSuperHackers @bugfix bobtista 13/07/2026 Idle while minimized like the Win32 engine did
	// when iconic, instead of simulating and rendering at full speed in the background. Multiplayer
	// keeps running its logic, and TheLAN stays serviced so lobby peers still see us.
	if (m_sdlWindow != NULL)
	{
		while ((SDL_GetWindowFlags(m_sdlWindow) & SDL_WINDOW_MINIMIZED) != 0)
		{
			SDL_Delay(5);
			serviceWindowsOS();

			if (TheLAN != NULL)
			{
				TheLAN->setIsActive(isActive());
				TheLAN->update();
			}

#if defined(GENONLINE)
			if (GenOnlineServicesManager::GetInstance() != NULL)
			{
				GenOnlineServicesManager::GetInstance()->Tick();
			}

			if (getQuitting() || shouldKeepRunningInBackground())
#else
			if (getQuitting() || TheGameLogic->isInInternetGame() || TheGameLogic->isInLanGame())
#endif
			{
				break;
			}
		}
	}

	static bool autoExitInitialized = false;
	static Uint64 autoExitStartTicks = 0;
	static int autoExitSeconds = 0;
	if (!autoExitInitialized)
	{
		autoExitInitialized = true;
		autoExitStartTicks = SDL_GetTicks();
		autoExitSeconds = GgcFlags::IntValue(GgcFlag_AutoExitSeconds);
	}
	if (autoExitSeconds > 0 && SDL_GetTicks() - autoExitStartTicks >= static_cast<Uint64>(autoExitSeconds) * MSEC_PER_SECOND)
	{
		// TheSuperHackers @bugfix bobtista 12/07/2026 Was std::exit(0), which
		// bypassed engine shutdown: the texture-loader thread then died at
		// atexit and unregistered into the already-destructed exception-handler
		// thread list (0xC0000005 on every win64 harness exit). Quit through
		// the engine like the window close path, so auto-exit runs exercise
		// the same teardown players get.
		setQuitting(true);
	}
}

void SDL3GameEngine::serviceWindowsOS()
{
	pollSDL3Events();
}

Bool SDL3GameEngine::isActive()
{
	return m_isActive;
}

void SDL3GameEngine::setIsActive(Bool isActive)
{
	m_isActive = isActive;
}

// TheSuperHackers @bugfix bobtista 13/07/2026 Route window close through the message stream like
// the Win32 WM_CLOSE handler: in a match this opens the quit menu (and a repeat triggers the
// self destruct and a sequenced quit) instead of instantly killing the process without a clean
// multiplayer disconnect.
static void requestApplicationQuit(GameEngine *engine)
{
	if (engine != NULL && !engine->getQuitting())
	{
		if (TheMessageStream != NULL && TheMessageStream->isReadyForMessages())
		{
			TheMessageStream->appendMessage(GameMessage::MSG_META_DEMO_INSTANT_QUIT);
		}
		else
		{
			engine->setQuitting(TRUE);
		}
	}
}

#if defined(__linux__)
// The menus rebuild for a resolution the window took by itself, as the options menu does after a change. Only with
// the shell up and idle: in a match or a map load the rebuild would tear down and run again every screen on the
// shell stack (the LAN lobby leaves and rejoins), and with the options open it would close them. Until then the
// screens keep the old layout. shortcut: a match keeps its old layout to the end, as the options never change the
// resolution in a match; rebuild the control bar there too if that matters.
void SDL3GameEngine::rebuildLayoutsWhenIdle()
{
	if (!m_layoutsNeedRebuild || TheShell == nullptr || !TheShell->isShellActive() || TheShell->getOptionsLayout(FALSE) != nullptr
		|| (TheGameLogic != nullptr && TheGameLogic->isLoadingMap()))
	{
		return;
	}
	m_layoutsNeedRebuild = false;
	TheShell->recreateWindowLayouts();
	if (TheInGameUI != nullptr)
	{
		TheInGameUI->recreateControlBar();
		TheInGameUI->refreshCustomUiResources();
		TheInGameUI->calcUnitInfoScaleFactor();
	}
}
#endif

void SDL3GameEngine::pollSDL3Events()
{
	updateTextInputState();

	SDL_Event event;
	while (SDL_PollEvent(&event))
	{
		switch (event.type)
		{
			case SDL_EVENT_QUIT:
				requestApplicationQuit(this);
				break;

			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
			case SDL_EVENT_WINDOW_FOCUS_GAINED:
			case SDL_EVENT_WINDOW_FOCUS_LOST:
			case SDL_EVENT_WINDOW_MOUSE_ENTER:
			case SDL_EVENT_WINDOW_MOUSE_LEAVE:
			case SDL_EVENT_WINDOW_RESIZED:
			case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
				handleWindowEvent(event.window);
				break;

			case SDL_EVENT_KEY_DOWN:
			case SDL_EVENT_KEY_UP:
				handleKeyboardEvent(event.key);
				break;

			case SDL_EVENT_TEXT_INPUT:
				handleTextInputEvent(event.text);
				break;

			case SDL_EVENT_MOUSE_MOTION:
				handleMouseMotionEvent(event.motion);
				break;

			case SDL_EVENT_MOUSE_BUTTON_DOWN:
			case SDL_EVENT_MOUSE_BUTTON_UP:
				handleMouseButtonEvent(event.button);
				break;

			case SDL_EVENT_MOUSE_WHEEL:
				handleMouseWheelEvent(event.wheel);
				break;

#if defined(__ANDROID__)
			case SDL_EVENT_FINGER_DOWN:
			case SDL_EVENT_FINGER_MOTION:
			case SDL_EVENT_FINGER_UP:
			case SDL_EVENT_FINGER_CANCELED:
				androidTouchHandle(event.tfinger);
				break;
#endif

			default:
				break;
		}
	}

}

void SDL3GameEngine::handleKeyboardEvent(const SDL_KeyboardEvent &event)
{
	SDL3Keyboard *keyboard = static_cast<SDL3Keyboard *>(TheKeyboard);
	if (keyboard != NULL)
	{
		keyboard->addSDL3KeyEvent(event);
	}

	// TheSuperHackers @bugfix bobtista 09/06/2026 SDL does not emit a TEXT_INPUT event for Return,
	// and the text-entry gadget only commits on GWM_IME_CHAR(VK_RETURN) - the form the Windows IME
	// delivers. Bridge Return here so chat and other text fields submit on Enter. Only text-entry
	// gadgets act on GWM_IME_CHAR(VK_RETURN); the regular key path still drives buttons and lists.
	if (event.down != 0 && event.repeat == 0 && TheWindowManager != NULL &&
		(event.scancode == SDL_SCANCODE_RETURN || event.scancode == SDL_SCANCODE_KP_ENTER))
	{
		GameWindow *focus = TheWindowManager->winGetFocus();
		if (focus != NULL)
		{
			TheWindowManager->winSendInputMsg(focus, GWM_IME_CHAR, VK_RETURN, 0);
		}
	}
}

void SDL3GameEngine::handleTextInputEvent(const SDL_TextInputEvent &event)
{
	if (TheWindowManager == NULL || event.text == NULL)
	{
		return;
	}

	GameWindow *window = TheWindowManager->winGetFocus();
	if (window == NULL)
	{
		return;
	}

	const char *text = event.text;
	size_t remaining = SDL_strlen(text);
	while (remaining > 0)
	{
		Uint32 codepoint = SDL_StepUTF8(&text, &remaining);
		if (codepoint == SDL_INVALID_UNICODE_CODEPOINT)
		{
			continue;
		}
		if (codepoint >= 32 || codepoint == '\n')
		{
			TheWindowManager->winSendInputMsg(window, GWM_IME_CHAR, static_cast<WindowMsgData>(codepoint), 0);
		}
	}
}

void SDL3GameEngine::handleMouseMotionEvent(const SDL_MouseMotionEvent &event)
{
	// TheSuperHackers @bugfix bobtista 02/09/2026 A headless run installs MouseDummy, which is
	// not an SDL3Mouse, so a real mouse event reaching this cast wrote through a bogus buffer.
	if (TheGlobalData != NULL && TheGlobalData->m_headless)
	{
		return;
	}
	SDL3Mouse *mouse = static_cast<SDL3Mouse *>(TheMouse);
	if (mouse != NULL)
	{
		mouse->addSDL3MotionEvent(event);
	}
}

void SDL3GameEngine::handleMouseButtonEvent(const SDL_MouseButtonEvent &event)
{
	// TheSuperHackers @bugfix bobtista 02/09/2026 A headless run installs MouseDummy, which is
	// not an SDL3Mouse, so a real mouse event reaching this cast wrote through a bogus buffer.
	if (TheGlobalData != NULL && TheGlobalData->m_headless)
	{
		return;
	}
	SDL3Mouse *mouse = static_cast<SDL3Mouse *>(TheMouse);
	if (mouse != NULL)
	{
		mouse->addSDL3ButtonEvent(event);
	}
}

void SDL3GameEngine::handleMouseWheelEvent(const SDL_MouseWheelEvent &event)
{
	// TheSuperHackers @bugfix bobtista 02/09/2026 A headless run installs MouseDummy, which is
	// not an SDL3Mouse, so a real mouse event reaching this cast wrote through a bogus buffer.
	if (TheGlobalData != NULL && TheGlobalData->m_headless)
	{
		return;
	}
	SDL3Mouse *mouse = static_cast<SDL3Mouse *>(TheMouse);
	if (mouse != NULL)
	{
		mouse->addSDL3WheelEvent(event);
	}
}

void SDL3GameEngine::handleWindowEvent(const SDL_WindowEvent &event)
{
	if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
	{
		requestApplicationQuit(this);
	}
	else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED)
	{
		setIsActive(true);
		if (TheKeyboard != NULL)
		{
			TheKeyboard->resetKeys();
		}
		if (TheMouse != NULL)
		{
			TheMouse->regainFocus();
			if (SDL_GetMouseFocus() == m_sdlWindow)
			{
				TheMouse->onCursorMovedInside();
			}
			else if (TheMouse->isCursorInside())
			{
				TheMouse->onCursorMovedOutside();
			}
		}
	}
	else if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
	{
#if defined(__linux__)
		// The Linux game resolution is the window size in pixels (SDL_WINDOW_HIGH_PIXEL_DENSITY). Moving to a monitor
		// with another scale, a scale change, or a fullscreen window mapped after startup changes the pixel size; follow
		// it, or bgfx renders at the new size while the game draws at the old one. Once per size, so a mode that SDL
		// cannot match exactly cannot bounce.
		static int s_lastW = 0;
		static int s_lastH = 0;
		int w = 0;
		int h = 0;
		SDL_GetWindowSizeInPixels(m_sdlWindow, &w, &h);
		// remember every size seen, also the ones that need no change, so a later return to a size is followed
		if (w > 0 && h > 0 && (w != s_lastW || h != s_lastH))
		{
			s_lastW = w;
			s_lastH = h;
			if (TheDisplay != NULL && (w != (Int)TheDisplay->getWidth() || h != (Int)TheDisplay->getHeight()))
			{
				if (TheDisplay->setDisplayMode(w, h, TheDisplay->getBitDepth(), TheDisplay->getWindowed()))
				{
					TheWritableGlobalData->m_xResolution = TheDisplay->getWidth();
					TheWritableGlobalData->m_yResolution = TheDisplay->getHeight();
					if (TheHeaderTemplateManager != nullptr)
						TheHeaderTemplateManager->onResolutionChanged();
					if (TheMouse != nullptr)
						TheMouse->onResolutionChanged();
					m_layoutsNeedRebuild = true;
				}
				else
				{
					s_lastW = 0;  // a failed size is tried again when the window comes back to it
					s_lastH = 0;
				}
			}
		}
#endif
	}
	else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
	{
		setIsActive(false);
		if (TheKeyboard != NULL)
		{
			TheKeyboard->resetKeys();
		}
		if (TheMouse != NULL)
		{
			TheMouse->loseFocus();
			if (TheMouse->isCursorInside())
			{
				TheMouse->onCursorMovedOutside();
			}
		}
	}
	else if (event.type == SDL_EVENT_WINDOW_MOUSE_ENTER)
	{
		if (TheMouse != NULL)
		{
			TheMouse->onCursorMovedInside();
			// TheSuperHackers @bugfix bobtista 11/07/2026 The window frequently
			// appears under an already-stationary cursor (save loads launched from
			// a harness or shortcut), in which case SDL never sends a motion event.
			// Reconcile the engine's position with the real cursor; reading the
			// live OS state makes this safe to repeat.
			TheMouse->syncPositionToSystemCursor();
		}
	}
	else if (event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
	{
		if (TheMouse != NULL && TheMouse->isCursorInside())
		{
			TheMouse->onCursorMovedOutside();
		}
	}
}

void SDL3GameEngine::updateTextInputState()
{
	if (m_sdlWindow == NULL)
	{
		return;
	}

	Bool wantsTextInput = FALSE;
	if (TheWindowManager != NULL && isActive())
	{
		GameWindow *focus = TheWindowManager->winGetFocus();
		if (focus != NULL)
		{
			const UnsignedInt style = focus->winGetStyle();
			wantsTextInput = ((style & GWS_ENTRY_FIELD) != 0 || (style & GWS_COMBO_BOX) != 0);
		}
	}

	if (wantsTextInput && !m_textInputActive)
	{
		m_textInputActive = SDL_StartTextInput(m_sdlWindow) ? TRUE : FALSE;
	}
	else if (!wantsTextInput && m_textInputActive)
	{
		SDL_StopTextInput(m_sdlWindow);
		m_textInputActive = FALSE;
	}
}

GameLogic *SDL3GameEngine::createGameLogic()
{
	return NEW W3DGameLogic;
}

GameClient *SDL3GameEngine::createGameClient()
{
	return NEW W3DGameClient;
}

ModuleFactory *SDL3GameEngine::createModuleFactory()
{
	return NEW W3DModuleFactory;
}

ThingFactory *SDL3GameEngine::createThingFactory()
{
	return NEW W3DThingFactory;
}

FunctionLexicon *SDL3GameEngine::createFunctionLexicon()
{
	return NEW W3DFunctionLexicon;
}

LocalFileSystem *SDL3GameEngine::createLocalFileSystem()
{
#if defined(_WIN32)
	return NEW Win32LocalFileSystem;
#else
	return NEW StdLocalFileSystem;
#endif
}

ArchiveFileSystem *SDL3GameEngine::createArchiveFileSystem()
{
	return NEW BIGFileSystem;
}

NetworkInterface *SDL3GameEngine::createNetwork()
{
	return NetworkInterface::createNetwork();
}

Radar *SDL3GameEngine::createRadar(Bool dummy)
{
	if (dummy)
	{
		return NEW RadarDummy;
	}
	return NEW W3DRadar;
}

AudioManager *SDL3GameEngine::createAudioManager(Bool dummy)
{
#if defined(RTS_HAS_MODERN_MEDIA)
	// TheSuperHackers @bugfix bobtista 30/04/2026 GGC_NO_AUDIO=1 forces the dummy audio manager.
	if (GgcFlags::Enabled(GgcFlag_NoAudio))
	{
		dummy = TRUE;
	}
#endif
#if defined(GENONLINE)
#if defined(RTS_HAS_MODERN_MEDIA)
	if (isOpenALMediaSelected())
		return NEW OpenALAudioManager(dummy);
#endif
#if defined(RTS_HAS_LEGACY_MEDIA)
	if (dummy)
		return NEW MilesAudioManagerDummy;
	return NEW MilesAudioManager;
#else
	return NEW OpenALAudioManager(dummy);
#endif
#elif defined(RTS_HAS_MODERN_MEDIA)
	return NEW OpenALAudioManager(dummy);
#else
	return NULL;
#endif
}

ParticleSystemManager *SDL3GameEngine::createParticleSystemManager(Bool dummy)
{
	if (dummy)
	{
		return NEW ParticleSystemManagerDummy;
	}
	return NEW W3DParticleSystemManager;
}

GameEngine *CreateGameEngine()
{
	return NEW SDL3GameEngine;
}

BOOL GGC_GetClientRect_SDL3(HWND hwnd, LPRECT rect)
{
	if (rect == nullptr)
	{
		return FALSE;
	}
	rect->left = 0;
	rect->top = 0;
	rect->right = 0;
	rect->bottom = 0;
	if (TheSDL3Window != nullptr)
	{
		int w = 0, h = 0;
		SDL_GetWindowSize(TheSDL3Window, &w, &h);
		rect->right = w;
		rect->bottom = h;
	}
	return TRUE;
}

#endif
