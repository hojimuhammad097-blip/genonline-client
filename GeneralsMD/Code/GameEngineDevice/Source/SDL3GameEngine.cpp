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
#include "GameClient/GadgetListBox.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/HeaderTemplate.h"
#include "GameClient/InGameUI.h"
#include "GameClient/Keyboard.h"
#include "GameClient/LookAtXlat.h"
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
#include "SDL3Device/GameClient/TouchInput.h"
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

extern "C" bool GenOnlineAndroidOpenURL(const char *url)
{
	if (url == nullptr || *url == '\0')
	{
		return false;
	}
	const bool opened = SDL_OpenURL(url);
	GenOnlineAndroidDiag("OpenURL ok=%d err=%s", opened ? 1 : 0, opened ? "" : SDL_GetError());
	return opened;
}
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
			GenOnlineAndroidDiag("lifecycle background type=%u", static_cast<unsigned>(event->type));
		}
		else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND)
		{
			s_androidBackgrounded.store(false);
			GenOnlineAndroidDiag("lifecycle foreground type=%u", static_cast<unsigned>(event->type));
		}
	}
	return true;
}

namespace
{
// GenOnline @feature arcticdolphin 24/12/2026 Native touch input ported from GeneralsZH-Android v1.4.3.
// Gestures below the message-stream boundary are resolved natively (TouchInput); camera and list scrolling
// go straight to the game; only selection boxes, placement and UI presses use raw mouse messages.

struct TouchState
{
	enum Phase
	{
		IDLE,
		PENDING,
		PANNING,
		TWOFINGER,
		MOMENTUM,
		PLACING,
		SELECTING,
		TARGETING,
		LIST_SCROLL,
		UI_PRESS
	};

	Phase phase = IDLE;
	SDL_FingerID finger1 = 0;
	SDL_FingerID finger2 = 0;
	float downX = 0.0f, downY = 0.0f;
	float lastX = 0.0f, lastY = 0.0f;
	Uint64 downTicks = 0;
	GameWindow *listBox = nullptr;
	Bool deferredPress = FALSE;

	float panLastPxX = 0.0f, panLastPxY = 0.0f;
	float panVelX = 0.0f, panVelY = 0.0f;
	float momentumX = 0.0f, momentumY = 0.0f;
	Uint64 momentumLastNs = 0;

	static const int PAN_SAMPLES = 16;
	float panSampleX[PAN_SAMPLES] = {};
	float panSampleY[PAN_SAMPLES] = {};
	Uint64 panSampleNs[PAN_SAMPLES] = {};
	int panSampleCount = 0;
	int panSampleNext = 0;

	float f1px = 0.0f, f1py = 0.0f, f2px = 0.0f, f2py = 0.0f;
	float twoCentroidLastX = 0.0f, twoCentroidLastY = 0.0f;
	float twoDistLastPx = 0.0f;
	float twoAngleLastRad = 0.0f;
	float twoTwistAccumRad = 0.0f;
	Bool twoRotateArmed = FALSE;
	float twoDownX1 = 0.0f, twoDownY1 = 0.0f, twoDownX2 = 0.0f, twoDownY2 = 0.0f;

	bool hasLastTap = false;
	Uint64 lastTapTicks = 0;
	float lastTapX = 0.0f, lastTapY = 0.0f;
};

TouchState s_touch;

const Uint64 LONG_PRESS_MS = 600;
const Uint64 SELECT_HOLD_MS = 250;
const float TAP_DEAD_ZONE_PX = 16.0f;
const Uint64 DOUBLE_TAP_MS = 350;
const float DOUBLE_TAP_DIST_PX = 40.0f;
const float TWO_FINGER_TAP_MAX_PX = 24.0f;
const float MOMENTUM_MIN_START_PX_PER_SEC = 120.0f;
const float MOMENTUM_STOP_PX_PER_SEC = 30.0f;
const float MOMENTUM_FRICTION_PER_60TH = 0.92f;
const Uint64 PAN_VELOCITY_WINDOW_NS = 80000000;
const Uint64 PAN_REST_BEFORE_LIFT_NS = 100000000;
const float ZOOM_PX_PER_TICK = 40.0f;
const float ZOOM_HEIGHT_PER_PIXEL = (float)View::ZoomHeightPerSecond / ZOOM_PX_PER_TICK;
const float PAN_PROJECT_MIN_PX = 16.0f;
const float TWO_FINGER_TWIST_ARM_RAD = 0.14f;
const float TOUCH_PI = 3.14159265358979323846f;

void touchMapToGame(SDL_Window *window, const SDL_TouchFingerEvent &event, float *px, float *py)
{
	int winW = 0, winH = 0;
	if (window != nullptr)
		SDL_GetWindowSize(window, &winW, &winH);
	if (TheDisplay != nullptr && TheDisplay->getWidth() > 0 && TheDisplay->getHeight() > 0)
	{
		*px = event.x * (float)TheDisplay->getWidth();
		*py = event.y * (float)TheDisplay->getHeight();
	}
	else
	{
		*px = event.x * (float)(winW > 0 ? winW : 1280);
		*py = event.y * (float)(winH > 0 ? winH : 720);
	}
}

static Bool gxScriptOwnsCamera(void)
{
	if (!TheTacticalView)
		return FALSE;
	if (TheInGameUI != NULL && !TheInGameUI->getInputEnabled())
		return TRUE;
	if (!TheTacticalView->isCameraMovementFinished())
		return TRUE;
	if (TheTacticalView->getCameraLock() != INVALID_ID)
		return TRUE;
	return TheTacticalView->getCameraLockDrawable() != NULL;
}

void applyCameraPan(float fromPxX, float fromPxY, float toPxX, float toPxY)
{
	if (!TheTacticalView)
		return;
	if (TheShell && TheShell->isShellActive())
		return;
	if (gxScriptOwnsCamera())
		return;

	const float stepX = toPxX - fromPxX;
	const float stepY = toPxY - fromPxY;
	const float stepLen = SDL_max(SDL_fabsf(stepX), SDL_fabsf(stepY));
	if (stepLen <= 0.0f)
		return;
	const float stretch = (stepLen < PAN_PROJECT_MIN_PX) ? (PAN_PROJECT_MIN_PX / stepLen) : 1.0f;
	ICoord2D fromScreen, toScreen;
	fromScreen.x = (Int)SDL_lroundf(fromPxX);
	fromScreen.y = (Int)SDL_lroundf(fromPxY);
	toScreen.x = (Int)SDL_lroundf(fromPxX + stepX * stretch);
	toScreen.y = (Int)SDL_lroundf(fromPxY + stepY * stretch);

	Coord3D worldFrom, worldTo;
	const Bool fromOk = TheTacticalView->screenToTerrain(&fromScreen, &worldFrom);
	const Bool toOk = TheTacticalView->screenToTerrain(&toScreen, &worldTo);
	if (!fromOk || !toOk)
		return;

	Coord3D pos = TheTacticalView->getPosition();
	pos.x += (worldFrom.x - worldTo.x) / stretch;
	pos.y += (worldFrom.y - worldTo.y) / stretch;
	TheTacticalView->userSetPosition(pos);
	TheTacticalView->forceRedraw();
}

void applyCameraZoom(float distDeltaPx)
{
	if (!TheTacticalView || distDeltaPx == 0.0f)
		return;
	if (TheShell && TheShell->isShellActive())
		return;
	if (gxScriptOwnsCamera())
		return;
	const Real zoomDelta = -distDeltaPx * ZOOM_HEIGHT_PER_PIXEL;
	TheTacticalView->userZoom(zoomDelta);
}

void applyCameraRotate(float deltaRad)
{
	if (!TheTacticalView || deltaRad == 0.0f)
		return;
	if (TheShell && TheShell->isShellActive())
		return;
	if (gxScriptOwnsCamera())
		return;
	TheTacticalView->userSetAngle(TheTacticalView->getAngle() + (Real)deltaRad);
}

ICoord2D touchPixel(float x, float y)
{
	ICoord2D p;
	p.x = (Int)x;
	p.y = (Int)y;
	return p;
}

Bool isRealUiHit(GameWindow *hit)
{
	return hit != nullptr && BitIsSet(hit->winGetStyle(), GWS_PUSH_BUTTON);
}

Bool touchPointBelongsToUi(Real px, Real py)
{
	return TheWindowManager != nullptr &&
	       TheWindowManager->getWindowForInputAt((Int)px, (Int)py) != nullptr;
}

GameWindow *listBoxAt(Real px, Real py)
{
	if (TheWindowManager == nullptr)
		return nullptr;
	for (GameWindow *w = TheWindowManager->getWindowUnderCursor((Int)px, (Int)py); w != nullptr; w = w->winGetParent())
	{
		if (BitIsSet(w->winGetStyle(), GWS_SCROLL_LISTBOX))
			return w;
	}
	return nullptr;
}

void pushMousePosition(float x, float y)
{
	if (!TheMessageStream)
		return;
	GameMessage *msg = TheMessageStream->appendMessage(GameMessage::MSG_RAW_MOUSE_POSITION);
	msg->appendPixelArgument(touchPixel(x, y));
	msg->appendIntegerArgument(TheKeyboard ? TheKeyboard->getModifierFlags() : 0);
}

void resetPanSamples()
{
	s_touch.panSampleCount = 0;
	s_touch.panSampleNext = 0;
}

void recordPanSample(float x, float y, Uint64 ns)
{
	const int i = s_touch.panSampleNext;
	s_touch.panSampleX[i] = x;
	s_touch.panSampleY[i] = y;
	s_touch.panSampleNs[i] = ns;
	s_touch.panSampleNext = (i + 1) % TouchState::PAN_SAMPLES;
	if (s_touch.panSampleCount < TouchState::PAN_SAMPLES)
		++s_touch.panSampleCount;
}

void panReleaseVelocity(Uint64 liftNs, float &velX, float &velY)
{
	velX = velY = 0.0f;
	if (s_touch.panSampleCount < 2)
		return;
	const int n = TouchState::PAN_SAMPLES;
	const int newest = (s_touch.panSampleNext - 1 + n) % n;
	const Uint64 newestNs = s_touch.panSampleNs[newest];
	if (liftNs > newestNs && liftNs - newestNs > PAN_REST_BEFORE_LIFT_NS)
		return;
	int oldest = newest;
	for (int k = 1; k < s_touch.panSampleCount; ++k)
	{
		const int i = (newest - k + n) % n;
		if (newestNs - s_touch.panSampleNs[i] > PAN_VELOCITY_WINDOW_NS)
			break;
		oldest = i;
	}
	if (oldest == newest)
		return;
	const float dt = (float)(newestNs - s_touch.panSampleNs[oldest]) * 1.0e-9f;
	if (dt <= 0.0f)
		return;
	velX = (s_touch.panSampleX[newest] - s_touch.panSampleX[oldest]) / dt;
	velY = (s_touch.panSampleY[newest] - s_touch.panSampleY[oldest]) / dt;
}

void pushPointerGone()
{
	pushMousePosition(-1.0f, -1.0f);
}

void pushMouseButton(GameMessage::Type type, float x, float y)
{
	if (!TheMessageStream)
		return;
	GameMessage *msg = TheMessageStream->appendMessage(type);
	msg->appendPixelArgument(touchPixel(x, y));
	msg->appendIntegerArgument(TheKeyboard ? TheKeyboard->getModifierFlags() : 0);
	msg->appendIntegerArgument((Int)SDL_GetTicks());
}

void enforceNoPointerScrollWithoutFinger()
{
	if (TheLookAtTranslator == nullptr)
		return;
	const Bool noFinger = (s_touch.phase == TouchState::IDLE || s_touch.phase == TouchState::MOMENTUM);
	if (noFinger && TheLookAtTranslator->isPointerScrollActive())
		TheLookAtTranslator->cancelScrolling();
}

void applyPendingCameraMotion()
{
	enforceNoPointerScrollWithoutFinger();

	if (s_touch.phase == TouchState::PANNING)
	{
		applyCameraPan(s_touch.panLastPxX, s_touch.panLastPxY, s_touch.lastX, s_touch.lastY);
		s_touch.panLastPxX = s_touch.lastX;
		s_touch.panLastPxY = s_touch.lastY;
	}
	else if (s_touch.phase == TouchState::TWOFINGER)
	{
		const float cx = (s_touch.f1px + s_touch.f2px) * 0.5f;
		const float cy = (s_touch.f1py + s_touch.f2py) * 0.5f;
		applyCameraPan(s_touch.twoCentroidLastX, s_touch.twoCentroidLastY, cx, cy);
		s_touch.twoCentroidLastX = cx;
		s_touch.twoCentroidLastY = cy;

		const float dx = s_touch.f2px - s_touch.f1px, dy = s_touch.f2py - s_touch.f1py;
		const float dist = SDL_sqrtf(dx * dx + dy * dy);
		applyCameraZoom(dist - s_touch.twoDistLastPx);
		s_touch.twoDistLastPx = dist;

		const float angle = SDL_atan2f(dy, dx);
		float twist = angle - s_touch.twoAngleLastRad;
		while (twist > TOUCH_PI) { twist -= 2.0f * TOUCH_PI; }
		while (twist < -TOUCH_PI) { twist += 2.0f * TOUCH_PI; }
		s_touch.twoAngleLastRad = angle;

		if (s_touch.twoRotateArmed)
		{
			applyCameraRotate(twist);
		}
		else
		{
			s_touch.twoTwistAccumRad += twist;
			if (SDL_fabsf(s_touch.twoTwistAccumRad) >= TWO_FINGER_TWIST_ARM_RAD)
				s_touch.twoRotateArmed = TRUE;
		}
	}
	else if (s_touch.phase == TouchState::MOMENTUM)
	{
		const Uint64 nowNs = SDL_GetTicksNS();
		float dt = (float)(nowNs - s_touch.momentumLastNs) * 1.0e-9f;
		s_touch.momentumLastNs = nowNs;
		if (dt > 0.05f)
			dt = 0.05f;
		const float newX = s_touch.momentumX + s_touch.panVelX * dt;
		const float newY = s_touch.momentumY + s_touch.panVelY * dt;
		applyCameraPan(s_touch.momentumX, s_touch.momentumY, newX, newY);
		s_touch.momentumX = newX;
		s_touch.momentumY = newY;
		const float friction = SDL_powf(MOMENTUM_FRICTION_PER_60TH, dt * 60.0f);
		s_touch.panVelX *= friction;
		s_touch.panVelY *= friction;
		const float speed = SDL_fabsf(s_touch.panVelX) + SDL_fabsf(s_touch.panVelY);
		if (speed < MOMENTUM_STOP_PX_PER_SEC)
			s_touch.phase = TouchState::IDLE;
	}
}

void handleTouchEvent(SDL_Window *window, const SDL_Event &event)
{
	float px = 0.0f, py = 0.0f;
	touchMapToGame(window, event.tfinger, &px, &py);

	const Bool touchIsOnUi =
		(s_touch.phase == TouchState::UI_PRESS) ||
		touchPointBelongsToUi(px, py);

	if (TheMouse && !touchIsOnUi)
	{
		SDL3Mouse *sdlMouse = dynamic_cast<SDL3Mouse *>(TheMouse);
		if (sdlMouse)
			sdlMouse->setTouchCursorPos((Int)px, (Int)py);
	}

	if (TheInGameUI && !touchIsOnUi)
	{
		TheInGameUI->setTouchAimPoint((Int)px, (Int)py,
		                              TouchInput::hasArmedCommand()
		                                ? TouchInput::armedTargetValid((Int)px, (Int)py)
		                                : FALSE);
	}

	switch (event.type)
	{
	case SDL_EVENT_FINGER_DOWN:
		if (s_touch.phase == TouchState::IDLE || s_touch.phase == TouchState::MOMENTUM)
		{
			GameWindow *uiHit = TheWindowManager
				? TheWindowManager->getWindowUnderCursor((Int)px, (Int)py)
				: nullptr;
			if (uiHit != nullptr && !isRealUiHit(uiHit))
			{
				GameWindow *disabledHit = uiHit->winPointInChild((Int)px, (Int)py, TRUE);
				if (isRealUiHit(disabledHit) && !BitIsSet(disabledHit->winGetStatus(), WIN_STATUS_ENABLED))
					uiHit = disabledHit;
			}
			if (isRealUiHit(uiHit))
			{
				s_touch.finger1 = event.tfinger.fingerID;
				s_touch.phase = TouchState::UI_PRESS;
				s_touch.downX = s_touch.lastX = px;
				s_touch.downY = s_touch.lastY = py;
				s_touch.downTicks = SDL_GetTicks();
				pushMousePosition(px, py);
				s_touch.deferredPress =
					BitIsSet(uiHit->winGetStyle(), GWS_PUSH_BUTTON) &&
					BitIsSet(uiHit->winGetStatus(), WIN_STATUS_ON_MOUSE_DOWN) &&
					BitIsSet(uiHit->winGetStatus(), WIN_STATUS_ENABLED) &&
					!BitIsSet(uiHit->winGetStatus(), WIN_STATUS_CHECK_LIKE);
				if (!s_touch.deferredPress)
					pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_DOWN, px, py);
				TouchInput::reportUiHold((Int)px, (Int)py, TRUE);
				break;
			}

			if (TheInGameUI && TheInGameUI->getGUICommand() != nullptr && !touchPointBelongsToUi(px, py))
			{
				s_touch.finger1 = event.tfinger.fingerID;
				s_touch.phase = TouchState::TARGETING;
				s_touch.downX = s_touch.lastX = px;
				s_touch.downY = s_touch.lastY = py;
				s_touch.downTicks = SDL_GetTicks();
				TouchInput::beginAiming((Int)px, (Int)py);
				break;
			}

			s_touch.finger1 = event.tfinger.fingerID;
			s_touch.phase = TouchState::PENDING;
			s_touch.downX = s_touch.lastX = px;
			s_touch.downY = s_touch.lastY = py;
			s_touch.downTicks = SDL_GetTicks();
			s_touch.listBox = listBoxAt(px, py);
			const Bool inRealGame = (TheGameLogic != nullptr && TheGameLogic->isInGame() &&
			                         !TheGameLogic->isInShellGame());
			if (!inRealGame)
				pushMousePosition(px, py);
		}
		else if (s_touch.phase == TouchState::PENDING || s_touch.phase == TouchState::PANNING ||
		         s_touch.phase == TouchState::TARGETING)
		{
			s_touch.finger2 = event.tfinger.fingerID;
			s_touch.f1px = s_touch.lastX;
			s_touch.f1py = s_touch.lastY;
			s_touch.f2px = px;
			s_touch.f2py = py;
			s_touch.twoDownX1 = s_touch.f1px;
			s_touch.twoDownY1 = s_touch.f1py;
			s_touch.twoDownX2 = s_touch.f2px;
			s_touch.twoDownY2 = s_touch.f2py;
			s_touch.twoCentroidLastX = (s_touch.f1px + s_touch.f2px) * 0.5f;
			s_touch.twoCentroidLastY = (s_touch.f1py + s_touch.f2py) * 0.5f;
			{
				const float ddx = s_touch.f2px - s_touch.f1px, ddy = s_touch.f2py - s_touch.f1py;
				s_touch.twoDistLastPx = SDL_sqrtf(ddx * ddx + ddy * ddy);
				s_touch.twoAngleLastRad = SDL_atan2f(ddy, ddx);
				s_touch.twoTwistAccumRad = 0.0f;
				s_touch.twoRotateArmed = FALSE;
			}
			s_touch.phase = TouchState::TWOFINGER;
		}
		else if (s_touch.phase == TouchState::PLACING)
		{
			if (TheInGameUI)
				TheInGameUI->placeBuildAvailable(nullptr, nullptr);
			s_touch.phase = TouchState::IDLE;
		}
		else if (s_touch.phase == TouchState::SELECTING)
		{
			pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_UP, s_touch.lastX, s_touch.lastY);
			s_touch.phase = TouchState::IDLE;
		}
		break;

	case SDL_EVENT_FINGER_MOTION:
		if (event.tfinger.fingerID == s_touch.finger1)
		{
			s_touch.lastX = px;
			s_touch.lastY = py;
			if (s_touch.phase == TouchState::PANNING)
				recordPanSample(px, py, event.tfinger.timestamp);
			if (s_touch.phase == TouchState::TWOFINGER)
			{
				s_touch.f1px = px;
				s_touch.f1py = py;
			}
		}
		else if (s_touch.phase == TouchState::TWOFINGER && event.tfinger.fingerID == s_touch.finger2)
		{
			s_touch.f2px = px;
			s_touch.f2py = py;
		}
		else
		{
			break;
		}

		if (s_touch.phase == TouchState::PENDING && event.tfinger.fingerID == s_touch.finger1)
		{
			const float moved = SDL_fabsf(px - s_touch.downX) + SDL_fabsf(py - s_touch.downY);
			if (moved >= TAP_DEAD_ZONE_PX)
			{
				if (s_touch.listBox != nullptr && listBoxAt(s_touch.downX, s_touch.downY) == s_touch.listBox)
				{
					GadgetListBoxTouchScrollBegin(s_touch.listBox, (Int)s_touch.downY);
					GadgetListBoxTouchScrollMove(s_touch.listBox, (Int)py);
					s_touch.phase = TouchState::LIST_SCROLL;
				}
				else if (TheInGameUI && TheInGameUI->getPendingPlaceType())
				{
					pushMousePosition(s_touch.downX, s_touch.downY);
					pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_DOWN, s_touch.downX, s_touch.downY);
					pushMousePosition(px, py);
					s_touch.phase = TouchState::PLACING;
				}
				else if ((SDL_GetTicks() - s_touch.downTicks) >= SELECT_HOLD_MS)
				{
					pushMousePosition(s_touch.downX, s_touch.downY);
					pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_DOWN, s_touch.downX, s_touch.downY);
					pushMousePosition(px, py);
					s_touch.phase = TouchState::SELECTING;
				}
				else
				{
					s_touch.phase = TouchState::PANNING;
					s_touch.panLastPxX = px;
					s_touch.panLastPxY = py;
					resetPanSamples();
					recordPanSample(px, py, event.tfinger.timestamp);
				}
			}
		}
		else if (s_touch.phase == TouchState::LIST_SCROLL && event.tfinger.fingerID == s_touch.finger1)
		{
			if (listBoxAt(s_touch.downX, s_touch.downY) == s_touch.listBox)
				GadgetListBoxTouchScrollMove(s_touch.listBox, (Int)py);
		}
		else if (s_touch.phase == TouchState::SELECTING && event.tfinger.fingerID == s_touch.finger1)
		{
			pushMousePosition(px, py);
		}
		else if (s_touch.phase == TouchState::TARGETING && event.tfinger.fingerID == s_touch.finger1)
		{
			if (TheInGameUI)
			{
				TheInGameUI->setTouchAimPoint((Int)px, (Int)py,
				                              TouchInput::armedTargetValid((Int)px, (Int)py));
			}
		}
		else if (s_touch.phase == TouchState::PLACING && event.tfinger.fingerID == s_touch.finger1)
		{
			pushMousePosition(px, py);
		}
		break;

	case SDL_EVENT_FINGER_UP:
	case SDL_EVENT_FINGER_CANCELED:
		if (event.tfinger.fingerID != s_touch.finger1 &&
		    !(s_touch.phase == TouchState::TWOFINGER && event.tfinger.fingerID == s_touch.finger2))
			break;
		{
			bool continueAsSinglePan = false;
			bool startedMomentum = false;

			switch (s_touch.phase)
			{
				case TouchState::PENDING:
					if (event.type == SDL_EVENT_FINGER_CANCELED)
						break;
					if ((SDL_GetTicks() - s_touch.downTicks) >= LONG_PRESS_MS &&
					    TouchInput::lookAtRadarPoint((Int)s_touch.downX, (Int)s_touch.downY))
						break;
					if ((SDL_GetTicks() - s_touch.downTicks) >= LONG_PRESS_MS &&
					    !(TheInGameUI && TheInGameUI->getPendingPlaceType()) &&
					    !touchPointBelongsToUi(s_touch.downX, s_touch.downY))
					{
						TouchInput::cancelOrDeselect();
						break;
					}
					{
						if (TheWindowManager)
						{
							ICoord2D uiPoint;
							uiPoint.x = (Int)s_touch.downX;
							uiPoint.y = (Int)s_touch.downY;
							TheWindowManager->winProcessMouseEvent(GWM_MOUSE_POS, &uiPoint, nullptr);

							const Bool shellLongPress =
								(TheShell && TheShell->isShellActive()) &&
								(SDL_GetTicks() - s_touch.downTicks) >= LONG_PRESS_MS;

							const GameWindowMessage downMsg = shellLongPress ? GWM_RIGHT_DOWN : GWM_LEFT_DOWN;
							const GameWindowMessage upMsg   = shellLongPress ? GWM_RIGHT_UP   : GWM_LEFT_UP;

							const WinInputReturnCode usedDown =
								TheWindowManager->winProcessMouseEvent(downMsg, &uiPoint, nullptr);
							const WinInputReturnCode usedUp =
								TheWindowManager->winProcessMouseEvent(upMsg, &uiPoint, nullptr);

							ICoord2D nowhere;
							nowhere.x = -1;
							nowhere.y = -1;
							TheWindowManager->winProcessMouseEvent(GWM_MOUSE_POS, &nowhere, nullptr);

							if (usedDown == WIN_INPUT_USED || usedUp == WIN_INPUT_USED)
								break;
						}

						const float distFromLastTap = SDL_fabsf(s_touch.downX - s_touch.lastTapX)
						                             + SDL_fabsf(s_touch.downY - s_touch.lastTapY);
						const bool isDoubleTap = s_touch.hasLastTap
							&& (SDL_GetTicks() - s_touch.lastTapTicks) <= DOUBLE_TAP_MS
							&& distFromLastTap <= DOUBLE_TAP_DIST_PX;

						if (TheInGameUI && TheInGameUI->getPendingPlaceType())
						{
							pushMousePosition(s_touch.downX, s_touch.downY);
							pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_DOWN, s_touch.downX, s_touch.downY);
							pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_UP, s_touch.downX, s_touch.downY);
						}
						else if (isDoubleTap)
						{
							TouchInput::doubleTap((Int)s_touch.downX, (Int)s_touch.downY);
						}
						else
						{
							TouchInput::tap((Int)s_touch.downX, (Int)s_touch.downY);
						}

						s_touch.hasLastTap = !isDoubleTap;
						if (!isDoubleTap)
						{
							s_touch.lastTapTicks = SDL_GetTicks();
							s_touch.lastTapX = s_touch.downX;
							s_touch.lastTapY = s_touch.downY;
						}
					}
					break;

				case TouchState::PANNING:
					panReleaseVelocity(event.tfinger.timestamp, s_touch.panVelX, s_touch.panVelY);
					if (SDL_fabsf(s_touch.panVelX) + SDL_fabsf(s_touch.panVelY) >= MOMENTUM_MIN_START_PX_PER_SEC)
					{
						s_touch.momentumX = s_touch.lastX;
						s_touch.momentumY = s_touch.lastY;
						s_touch.momentumLastNs = SDL_GetTicksNS();
						s_touch.phase = TouchState::MOMENTUM;
						startedMomentum = true;
					}
					break;

				case TouchState::TWOFINGER:
					if (event.type != SDL_EVENT_FINGER_CANCELED)
					{
						const float move1 = SDL_fabsf(s_touch.f1px - s_touch.twoDownX1) + SDL_fabsf(s_touch.f1py - s_touch.twoDownY1);
						const float move2 = SDL_fabsf(s_touch.f2px - s_touch.twoDownX2) + SDL_fabsf(s_touch.f2py - s_touch.twoDownY2);
						if (move1 < TWO_FINGER_TAP_MAX_PX && move2 < TWO_FINGER_TAP_MAX_PX)
						{
							TouchInput::cancelOrDeselect();
						}
						else
						{
							if (event.tfinger.fingerID == s_touch.finger1)
							{
								s_touch.finger1 = s_touch.finger2;
								s_touch.lastX = s_touch.panLastPxX = s_touch.f2px;
								s_touch.lastY = s_touch.panLastPxY = s_touch.f2py;
							}
							else
							{
								s_touch.panLastPxX = s_touch.lastX;
								s_touch.panLastPxY = s_touch.lastY;
							}
							s_touch.finger2 = 0;
							s_touch.phase = TouchState::PANNING;
							resetPanSamples();
							recordPanSample(s_touch.lastX, s_touch.lastY, event.tfinger.timestamp);
							continueAsSinglePan = true;
						}
					}
					break;

				case TouchState::PLACING:
					if (event.type == SDL_EVENT_FINGER_CANCELED)
					{
						if (TheInGameUI)
							TheInGameUI->placeBuildAvailable(nullptr, nullptr);
					}
					else
					{
						pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_UP, px, py);
					}
					break;

				case TouchState::SELECTING:
					pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_UP, px, py);
					break;

				case TouchState::TARGETING:
					if (event.type != SDL_EVENT_FINGER_CANCELED)
					{
						const float movedFromDown = SDL_fabsf(px - s_touch.downX) + SDL_fabsf(py - s_touch.downY);
						if ((SDL_GetTicks() - s_touch.downTicks) >= LONG_PRESS_MS &&
						    movedFromDown < TAP_DEAD_ZONE_PX)
						{
							TouchInput::cancelOrDeselect();
						}
						else
						{
							pushMousePosition(px, py);
							pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_DOWN, px, py);
							pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_UP, px, py);
						}
					}
					break;

				case TouchState::LIST_SCROLL:
					GadgetListBoxTouchScrollEnd();
					s_touch.listBox = nullptr;
					break;

				case TouchState::UI_PRESS:
				{
					const Bool readHold = (SDL_GetTicks() - s_touch.downTicks) >= LONG_PRESS_MS &&
						TouchInput::isDescriptionShown();
					pushMousePosition(s_touch.downX, s_touch.downY);
					if (s_touch.deferredPress)
					{
						if (!readHold && event.type != SDL_EVENT_FINGER_CANCELED)
						{
							pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_DOWN, s_touch.downX, s_touch.downY);
							pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_UP, s_touch.downX, s_touch.downY);
						}
					}
					else
					{
						if (readHold)
							TouchInput::withdrawReadButtonPress();
						pushMouseButton(GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_UP, s_touch.downX, s_touch.downY);
					}
					s_touch.deferredPress = FALSE;
					pushPointerGone();
					TouchInput::reportUiHold(0, 0, FALSE);
					break;
				}

				default:
					break;
			}

			if (!continueAsSinglePan)
			{
				if (!startedMomentum)
					s_touch.phase = TouchState::IDLE;
			}
		}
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
				if (m_sdlWindow != nullptr)
					handleTouchEvent(m_sdlWindow, event);
				break;
#endif

			default:
				break;
		}
	}

#if defined(__ANDROID__)
	// GenOnline @feature arcticdolphin 24/12/2026 Apply pending camera motion once per frame after draining all touch events.
	applyPendingCameraMotion();
#endif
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
#if defined(__ANDROID__)
	if (event.which == SDL_TOUCH_MOUSEID)
		return;
#endif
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
#if defined(__ANDROID__)
	if (event.which == SDL_TOUCH_MOUSEID)
		return;
#endif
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
#if defined(__ANDROID__)
	if (event.which == SDL_TOUCH_MOUSEID)
		return;
#endif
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
