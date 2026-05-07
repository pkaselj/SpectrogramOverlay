#include <Windows.h>

#include <cstdio>
#include <cstdint>
#include <mmdeviceapi.h>
#include <Audioclient.h>
#include <avrt.h>
#include <cmath>
#include <cassert>

#define OVY_NR_BINS 100

static int g_bins[OVY_NR_BINS] = { 0 };

static void Animate(uint32_t* px, int width, int height)
{
	size_t bin_width = width / OVY_NR_BINS;

	for (size_t y = 0; y < height; y++)
	{
		for (size_t x = 0; x < width; x++)
		{
			size_t bin = x / bin_width;
			if (y < height - g_bins[bin])
			{
				px[x + y * width] = 0;
			}
			else
			{
				px[x + y * width] = (0x88FF0000);
			}
		}
	}
}

int main(void)
{
	HWND taskbar = FindWindowA("Shell_TrayWnd", NULL);

	RECT rc;
	GetWindowRect(taskbar, &rc);

	int ovy_w = 500;
	int ovy_h = abs(rc.top - rc.bottom);
	int ovy_x = rc.left + 200;
	int ovy_y = rc.bottom - ovy_h;


	WNDCLASSA wc = { 0 };
	wc.lpfnWndProc = DefWindowProcA;
	wc.hInstance = GetModuleHandleA(NULL);
	wc.lpszClassName = "SpectrogramOverlayClass";
	RegisterClassA(&wc);

	HWND hwnd = CreateWindowExA(
		WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
		"SpectrogramOverlayClass",
		"",
		WS_POPUP,
		ovy_x,
		ovy_y,
		ovy_w,
		ovy_h,
		NULL,
		NULL,
		GetModuleHandleA(NULL),
		NULL
	);

	ShowWindow(hwnd, SW_SHOW);

	HDC screenDC = GetDC(NULL);
	HDC memDC = CreateCompatibleDC(screenDC);

	BITMAPINFO bmi = { 0 };
	bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bmi.bmiHeader.biWidth = ovy_w;
	bmi.bmiHeader.biHeight = -ovy_h; // top-down bitmap
	bmi.bmiHeader.biPlanes = 1;
	bmi.bmiHeader.biBitCount = 32;
	bmi.bmiHeader.biCompression = BI_RGB;

	void* bits = NULL;
	HBITMAP hBitmap = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
	SelectObject(memDC, hBitmap);

	POINT srcPos = { 0, 0 };
	SIZE size = { ovy_w, ovy_h };
	POINT winPos = { ovy_x, ovy_y };

	BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };

	// -----------------

	IMMDeviceEnumerator* enumr = NULL;
	IMMDevice* device = NULL;
	IAudioClient* client = NULL;
	IAudioCaptureClient* capture = NULL;

	CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&enumr);

	enumr->GetDefaultAudioEndpoint(eRender, eConsole, &device);
	device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&client);

	WAVEFORMATEX* fmt = NULL;
	client->GetMixFormat(&fmt);
	assert(fmt->nChannels == 2);

	client->Initialize(
		AUDCLNT_SHAREMODE_SHARED,
		AUDCLNT_STREAMFLAGS_LOOPBACK,
		0,
		0,
		fmt,
		NULL
	); // TODO: CALLBACK

	client->GetService(__uuidof(IAudioCaptureClient), (void**)&capture);
	client->Start();

	int current_bin = 0;

	while (1)
	{
		UINT32 packetFrames = 0;
		capture->GetNextPacketSize(&packetFrames);

		if (packetFrames > 0)
		{
			BYTE* data;
			UINT32 numFrames;
			DWORD flags;

			capture->GetBuffer(&data, &numFrames, &flags, NULL, NULL);

			float* samples = (float*)data;
			UINT32 count = numFrames * fmt->nChannels;
			
			float sum = 0.0f;
			for (int i = 0; i < count; i += fmt->nChannels)
			{
				float s = 0.5 * (samples[i] + samples[i + 1]);
				sum += s * s;
			}
			float rms = sqrtf(sum);
			float level = rms * 0.5f;
			level = (level > 1.0) ? 1.0 : level;

			g_bins[current_bin++ % OVY_NR_BINS] = level * ovy_h;

			capture->ReleaseBuffer(numFrames);

			Animate((uint32_t*)bits, ovy_w, ovy_h);
			UpdateLayeredWindow(hwnd, screenDC, &winPos, &size, memDC, &srcPos, 0, &bf, ULW_ALPHA);
		}

		Sleep(1);
	}

	DeleteObject(hBitmap);
	DeleteDC(memDC);
	ReleaseDC(NULL, screenDC);

	return 0;
}