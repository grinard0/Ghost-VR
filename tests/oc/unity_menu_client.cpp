// A Unity game on SteamVR's Unity plugin 1.x (Synth Riders 737, 577, 610: "hands work but no button"), as its report shows
// it reads the controllers: Unity's own input asks GetControllerState for the two hands, the plugin asks
// GetControllerStateWithPose for all 64 devices every frame (SteamVR_Controller.Update), which device is which hand, and the
// events. OpenVR 1.0.12's header is one with the game's IVRCompositor_022 and IVROverlay_018 and 64 device slots (1.0.10
// has 16). The stand-in runtime pulls the triggers (GVR_STUB_PRESS); run_unity_menu.sh reads what OpenComposite's log tells.
//
// The menu's press is the plugin's: the trigger's bit set in this frame's state and not in the last one's.
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>
#include "openvr.h"

static int g_fail;
static void check(bool ok, const char* what, const char* detail = "")
{
	printf("CHECK %s %s%s%s\n", ok ? "ok  " : "FAIL", what, *detail ? ": " : "", detail);
	if (!ok)
		g_fail++;
}

static DWORD WINAPI watchdog(LPVOID)
{
	Sleep(90000);
	printf("CHECK FAIL watchdog: the client hung\nCLIENT FAIL (hang)\n");
	fflush(stdout);
	TerminateProcess(GetCurrentProcess(), 3);
	return 0;
}

int main()
{
	char buf[256];
	setvbuf(stdout, nullptr, _IONBF, 0);
	CreateThread(nullptr, 0, watchdog, nullptr, 0, nullptr);

	WNDCLASSA wc{};
	wc.lpfnWndProc = DefWindowProcA;
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = "UnityWndClass";
	RegisterClassA(&wc);
	HWND window = CreateWindowA("UnityWndClass", "Menu", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 320, 200, nullptr, nullptr, wc.hInstance, nullptr);
	SetForegroundWindow(window);

	vr::EVRInitError err = vr::VRInitError_None;
	vr::IVRSystem* sys = vr::VR_Init(&err, vr::VRApplication_Scene);
	check(sys && err == vr::VRInitError_None, "VR_Init");
	if (!sys) {
		printf("CLIENT FAIL (%d)\n", g_fail);
		return 1;
	}
	uint32_t w = 0, h = 0;
	sys->GetRecommendedRenderTargetSize(&w, &h);
	ID3D11Device* dev = nullptr;
	ID3D11DeviceContext* ctx = nullptr;
	HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
	check(SUCCEEDED(hr), "D3D11CreateDevice");
	if (FAILED(hr)) {
		printf("CLIENT FAIL (%d)\n", g_fail);
		return 1;
	}
	D3D11_TEXTURE2D_DESC d{};
	d.Width = w;
	d.Height = h;
	d.MipLevels = d.ArraySize = 1;
	d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	d.SampleDesc.Count = 1;
	d.Usage = D3D11_USAGE_DEFAULT;
	d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	ID3D11Texture2D* eye = nullptr;
	dev->CreateTexture2D(&d, nullptr, &eye);

	const uint64_t trigger = vr::ButtonMaskFromId(vr::k_EButton_SteamVR_Trigger);
	uint64_t last[vr::k_unMaxTrackedDeviceCount] = {};
	int clicks[3] = {}, releases = 0, events = 0, frames = 0, validOthers = 0;
	// until a second after the third release (anything more would be a press nobody made), at most 45 s: how long the
	// session and the inputs take to come up depends on what else the Mac does
	const DWORD start = GetTickCount();
	DWORD over = 0;
	while (GetTickCount() - start < 45000 && (!over || GetTickCount() - over < 1000)) {
		for (MSG msg; PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE);)
			DispatchMessageA(&msg);
		vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
		vr::VRCompositor()->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);

		sys->GetTrackedDeviceIndexForControllerRole(vr::TrackedControllerRole_LeftHand);
		const vr::TrackedDeviceIndex_t right = sys->GetTrackedDeviceIndexForControllerRole(vr::TrackedControllerRole_RightHand);
		vr::VRControllerState_t st{};
		for (vr::TrackedDeviceIndex_t i = 1; i < 3; i++) // Unity's own input
			sys->GetControllerState(i, &st, sizeof(st));
		for (vr::TrackedDeviceIndex_t i = 0; i < vr::k_unMaxTrackedDeviceCount; i++) { // SteamVR_Controller.Update
			vr::TrackedDevicePose_t pose{};
			const bool valid = sys->GetControllerStateWithPose(vr::TrackingUniverseStanding, i, &st, sizeof(st), &pose);
			if (valid && (st.ulButtonPressed & trigger) && !(last[i] & trigger) && (i == 1 || i == 2))
				if (HWND front = GetForegroundWindow(); ++clicks[i]) // every window the log may name, as each pull comes
					printf("WINDOW %s\n", front == window ? "own" : front ? "other" : "none");
			if (valid && !(st.ulButtonPressed & trigger) && (last[i] & trigger) && ++releases == 3)
				over = GetTickCount();
			if (valid && i != 1 && i != 2)
				validOthers++;
			last[i] = st.ulButtonPressed;
		}
		for (vr::VREvent_t ev; sys->PollNextEvent(&ev, sizeof(ev));)
			if (ev.eventType == vr::VREvent_ButtonPress && ev.trackedDeviceIndex == right && ev.data.controller.button == vr::k_EButton_SteamVR_Trigger)
				events++;

		vr::Texture_t tex = { eye, vr::TextureType_DirectX, vr::ColorSpace_Gamma };
		vr::VRCompositor()->Submit(vr::Eye_Left, &tex);
		vr::VRCompositor()->Submit(vr::Eye_Right, &tex);
		frames++;
		Sleep(2);
	}
	snprintf(buf, sizeof(buf), "%d frames; right %d, left %d, press events of the right one %d", frames, clicks[2], clicks[1], events);
	check(clicks[2] == 2 && clicks[1] == 1 && events == 2, "each pull of the trigger is a new press for the plugin", buf);
	check(validOthers == 0, "no device but the hands has a state");
	vr::VR_Shutdown();
	printf(g_fail ? "CLIENT FAIL (%d)\n" : "CLIENT PASS\n", g_fail);
	return g_fail ? 1 : 0;
}
