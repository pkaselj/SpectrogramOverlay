#include <Windows.h>

#include <cstdio>
#include <cstdint>
#include <mmdeviceapi.h>
#include <Audioclient.h>
#include <avrt.h>
#include <cmath>
#include <cassert>
#include <barrier>
#include <iostream>
#include <thread>

#include "spsc_queue.hpp"

#include <fftw3.h>

#define OVY_NR_BINS 128
#define FFT_SIZE (OVY_NR_BINS * 2)

static float g_bins[OVY_NR_BINS] = { 0 };

static float* g_fftIn = NULL;
static fftwf_complex* g_fftOut = NULL;
fftwf_plan g_fftPlan;

#define NR_THREADS 2
static std::barrier g_init_barrier(NR_THREADS);

typedef struct
{
	size_t frames;
	LARGE_INTEGER timestamp;
} telemetry_t;

SPSCQueue<telemetry_t, 128> g_telemetry_queue;

static void PerformFFT(float* samples)
{

}

static void Animate(uint32_t* px, int width, int height)
{
	size_t bin_width = ceilf(width * 1.0f / OVY_NR_BINS);

	for (size_t y = 0; y < height; y++)
	{
		for (size_t x = 0; x < width; x++)
		{
			size_t bin = x / bin_width;
			if (y < (1.0f - g_bins[bin]) * height)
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



void TelemetryThread()
{
	LARGE_INTEGER fs;
	QueryPerformanceFrequency(&fs);

	assert(fs.QuadPart != 0);

	float fs_f = (float)fs.QuadPart;

	g_init_barrier.arrive_and_wait();

	telemetry_t data[2];

	if (!g_telemetry_queue.pop(&data[0]))
	{
		std::this_thread::sleep_for(std::chrono::microseconds(1));
	}

	while (true)
	{
		if (!g_telemetry_queue.pop(&data[1]))
		{
			std::this_thread::sleep_for(std::chrono::microseconds(1));
		}

		float time_ms = (data[1].timestamp.QuadPart - data[0].timestamp.QuadPart) / fs_f;

		std::cout << time_ms * 1000 << " : " << data[1].frames << std::endl;

		data[0] = data[1];
	}
}

void AudioThread()
{
	IMMDeviceEnumerator* enumr = NULL;
	IMMDevice* device = NULL;
	IAudioClient* client = NULL;
	IAudioCaptureClient* capture = NULL;
	HRESULT hr;

	hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	assert(SUCCEEDED(hr));

	hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&enumr);
	assert(SUCCEEDED(hr));

	enumr->GetDefaultAudioEndpoint(eRender, eConsole, &device);
	device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&client);

	WAVEFORMATEX* fmt = NULL;
	client->GetMixFormat(&fmt);
	assert(fmt->nChannels == 2);

	client->Initialize(
		AUDCLNT_SHAREMODE_SHARED,
		AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
		0,
		0,
		fmt,
		NULL
	);

	HANDLE hAudioEvent = CreateEvent(
		NULL,
		FALSE,
		FALSE,
		NULL
	);

	hr = client->SetEventHandle(hAudioEvent);
	assert(SUCCEEDED(hr));

	client->GetService(__uuidof(IAudioCaptureClient), (void**)&capture);
	client->Start();

	int current_bin = 0;

	LARGE_INTEGER timestamp;

	g_init_barrier.arrive_and_wait();

	while (true)
	{
		if (WaitForSingleObject(hAudioEvent, INFINITE) != WAIT_OBJECT_0)
			continue;

		UINT32 packetFrames = 0;

		while (true)
		{
			hr = capture->GetNextPacketSize(&packetFrames);
			if (FAILED(hr) || packetFrames == 0)
				break;

			BYTE* data;
			UINT32 numFrames;
			DWORD flags;

			capture->GetBuffer(&data, &numFrames, &flags, NULL, NULL);

			/*float* samples = (float*)data;
			UINT32 count = numFrames * fmt->nChannels;

			int j = 0;
			for (int i = 0; i < count; i += fmt->nChannels)
			{
				g_fftIn[j++] = 0.5f * (samples[i] + samples[i + 1]);
			}

			fftwf_execute(g_fftPlan);

			float max = 0.0f;
			for (j = 0; j < OVY_NR_BINS; j++)
			{
				float r = g_fftOut[j][0];
				float i = g_fftOut[j][1];
				float mag = sqrtf(r * r + i * i);
				mag = powf(mag, 0.5);
				g_bins[j] = mag * 0.2 + 0.8 * g_bins[j];
			}


			Animate((uint32_t*)bits, ovy_w, ovy_h);*/

			bool bOk = QueryPerformanceCounter(&timestamp);
			assert(bOk);

			g_telemetry_queue.push({ packetFrames, timestamp });

			capture->ReleaseBuffer(numFrames);
			//UpdateLayeredWindow(hwnd, screenDC, &winPos, &size, memDC, &srcPos, 0, &bf, ULW_ALPHA);

		}

	}

	client->Stop();

	CloseHandle(hAudioEvent);

	if (capture) capture->Release();
	if (client) client->Release();
	if (device) device->Release();
	if (enumr) enumr->Release();

	CoUninitialize();
}

int main(void)
{
	std::thread th_telemetry(TelemetryThread);
	std::thread th_audio(AudioThread);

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

	g_fftIn = (float*)fftwf_malloc(sizeof(float) * FFT_SIZE);
	g_fftOut = (fftwf_complex*)fftwf_malloc(sizeof(fftwf_complex) * FFT_SIZE);
	g_fftPlan = fftwf_plan_dft_r2c_1d(FFT_SIZE, g_fftIn, g_fftOut, FFTW_MEASURE);

	// -----------------

	while (true)
	{
		Sleep(100);
	}

	

	DeleteObject(hBitmap);
	DeleteDC(memDC);
	ReleaseDC(NULL, screenDC);

	fftwf_destroy_plan(g_fftPlan);
	fftwf_free(g_fftIn);
	g_fftIn = NULL;
	fftwf_free(g_fftOut);
	g_fftOut = NULL;

	th_telemetry.join();
	th_audio.join();

	return 0;
}