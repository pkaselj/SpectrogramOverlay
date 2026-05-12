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
#include <algorithm>

#include "spsc_queue.hpp"

#include <fftw3.h>

#define OVY_NR_BINS 2048
#define FFT_SIZE (OVY_NR_BINS * 2)

#define AUDIO_PACKET_SIZE 480

#define NR_THREADS 4
static std::barrier g_init_barrier(NR_THREADS);

static std::atomic<bool> g_is_running = true;

typedef struct
{
	LARGE_INTEGER timestamp;
} telemetry_t;

SPSCQueue<telemetry_t, 128> g_telemetry_queue;

typedef struct
{
	float samples[2 * AUDIO_PACKET_SIZE];
	size_t count;
} audio_packet_t;

SPSCQueue<audio_packet_t, 64> g_audio_queue;

typedef struct
{
	float bins[OVY_NR_BINS];
} audio_bins_t;

SPSCQueue<audio_bins_t, 64> g_visu_queue;

static float CalculateNormalizedPower(float* bins)
{
	float power = 0.0f;
	for (size_t i = 0; i < OVY_NR_BINS; i++)
	{
		power += bins[i] * bins[i];
	}
	return power / OVY_NR_BINS; // Normalize
}

static void Animate(float* bins, uint32_t* px, int width, int height)
{
	size_t bin_width = ceilf(width * 1.0f / OVY_NR_BINS);

	float power = CalculateNormalizedPower(bins);
	constexpr float max_shade = 0xFF;
	constexpr float min_shade = 0xFF;
	constexpr float max_x = 1.0f;
	constexpr float min_x = 0.0;
	constexpr float shade_factor = (max_shade - min_shade) / (max_x - min_x);
	uint32_t shade = (uint32_t)(power * shade_factor + min_shade) << 16;

	for (size_t y = 0; y < height; y++)
	{
		for (size_t x = 0; x < width; x++)
		{
			size_t bin = x / bin_width;
			if (y < (1.0f - bins[bin]) * height)
			{
				px[x + y * width] = 0;
			}
			else
			{
				px[x + y * width] = (0x88000000 | shade);
			}
		}
	}
}

void VisualizationThread()
{
	HWND taskbar = FindWindowA("Shell_TrayWnd", NULL);

	RECT rc;
	GetWindowRect(taskbar, &rc);

#if 1
	int ovy_w = 1000;
	int ovy_h = 50;
	int ovy_x = 0;
	int ovy_y = rc.top - ovy_h;
#else
	int ovy_w = 500;
	int ovy_h = 150;
	int ovy_x = 300;
	int ovy_y = 300;
#endif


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

	g_init_barrier.arrive_and_wait();

	while (g_is_running)
	{
		audio_bins_t packet;
		// Wait on signal
		while (!g_visu_queue.pop(&packet))
		{
			//_mm_pause();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}

		Animate(packet.bins, (uint32_t*)bits, ovy_w, ovy_h);
		UpdateLayeredWindow(hwnd, screenDC, &winPos, &size, memDC, &srcPos, 0, &bf, ULW_ALPHA);
	}

	DeleteObject(hBitmap);
	DeleteDC(memDC);
	ReleaseDC(NULL, screenDC);
}

void TelemetryThread()
{
	LARGE_INTEGER fs;
	QueryPerformanceFrequency(&fs);

	assert(fs.QuadPart != 0);

	float fs_f = (float)fs.QuadPart;

	g_init_barrier.arrive_and_wait();

	telemetry_t data;

	while (g_is_running)
	{
		if (!g_telemetry_queue.pop(&data))
		{
			std::this_thread::sleep_for(std::chrono::microseconds(1));
		}

		float time_us = 1.0e6f * data.timestamp.QuadPart / fs_f;

		printf("%3.04f us\n", time_us);
	}
}

void FFTThread()
{
	float* fftIn = NULL;
	fftwf_complex* fftOut = NULL;
	fftwf_plan fftPlan;

	fftIn = (float*)fftwf_malloc(sizeof(float) * FFT_SIZE);
	fftOut = (fftwf_complex*)fftwf_malloc(sizeof(fftwf_complex) * FFT_SIZE);
	fftPlan = fftwf_plan_dft_r2c_1d(FFT_SIZE, fftIn, fftOut, FFTW_MEASURE);

	g_init_barrier.arrive_and_wait();

	audio_bins_t previous_out;

	while (g_is_running)
	{
		audio_packet_t packet;
		// Wait on signal
		while (!g_audio_queue.pop(&packet))
		{
			//_mm_pause();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}

		telemetry_t telemetry;
		LARGE_INTEGER timestamp_start = {0};
		LARGE_INTEGER timestamp_end = {0};

		QueryPerformanceCounter(&timestamp_start);

		float* samples = (float*)packet.samples;

		int channels = 2; // fmt->nChannels
		assert((packet.count / channels) <= FFT_SIZE);

		memset(fftIn, 0, sizeof(float) * FFT_SIZE);

		int j = 0;
		for (int i = 0; i < packet.count; i += channels)
		{
			fftIn[j++] = 0.5f * (samples[i] + samples[i + 1]);
		}

		fftwf_execute(fftPlan);

		audio_bins_t out;
		float max = 0.0f;
		for (j = 0; j < OVY_NR_BINS; j++)
		{
			float r = fftOut[j][0];
			float i = fftOut[j][1];
			float mag = 0.0f;
			if(j != 0)
			 mag = 2.0f * sqrtf(r * r + i * i);
			mag = powf(mag, 0.5f);
			out.bins[j] = mag * 0.2f + 0.8f * previous_out.bins[j];
		}

		QueryPerformanceCounter(&timestamp_end);
		telemetry.timestamp.QuadPart = timestamp_end.QuadPart - timestamp_start.QuadPart;
		g_telemetry_queue.push(std::move(telemetry));

		previous_out = out;
		g_visu_queue.push(std::move(out));
	}

	fftwf_destroy_plan(fftPlan);
	fftwf_free(fftIn);
	fftwf_free(fftOut);
	fftIn = NULL;
	fftOut = NULL;
}

void AudioThread()
{
	// ----- MMCSS

	DWORD taskIdx = 0;
	HANDLE mmcssHandle = AvSetMmThreadCharacteristicsA("Audio", &taskIdx);
	assert(mmcssHandle != NULL);

	BOOL bOk = AvSetMmThreadPriority(
		mmcssHandle,
		AVRT_PRIORITY_CRITICAL
	);
	assert(bOk);

	// -----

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

	std::cout << "Samples per sec: " << fmt->nSamplesPerSec << std::endl;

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

	while (g_is_running)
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

			//assert(packetFrames == AUDIO_PACKET_SIZE); // For now

			audio_packet_t packet;
			packet.count = numFrames * fmt->nChannels;

			memcpy(packet.samples, data, packet.count * sizeof(float));
			g_audio_queue.push(std::move(packet));

			bool bOk = QueryPerformanceCounter(&timestamp);
			assert(bOk);

			capture->ReleaseBuffer(numFrames);
		}
	}

	client->Stop();

	CloseHandle(hAudioEvent);

	AvRevertMmThreadCharacteristics(mmcssHandle);

	if (capture) capture->Release();
	if (client) client->Release();
	if (device) device->Release();
	if (enumr) enumr->Release();

	CoUninitialize();
}

static HANDLE g_shutdown_event = INVALID_HANDLE_VALUE;

BOOL WINAPI HandlerRoutine(DWORD dwCtrlType)
{
	if (dwCtrlType == CTRL_C_EVENT || dwCtrlType == CTRL_BREAK_EVENT || dwCtrlType == CTRL_CLOSE_EVENT)
	{
		SetEvent(g_shutdown_event);
	}

	return TRUE;
}


int main(void)
{
	g_shutdown_event = CreateEvent(NULL, TRUE, FALSE, NULL);

	SetConsoleCtrlHandler(HandlerRoutine, TRUE);

	std::thread th_telemetry(TelemetryThread);
	std::thread th_audio(AudioThread);
	std::thread th_fft(FFTThread);
	std::thread th_visu(VisualizationThread);

	while (WaitForSingleObject(g_shutdown_event, INFINITE) != WAIT_OBJECT_0)
	{
		;
	}

	g_is_running = false;

	th_visu.join();
	th_fft.join();
	th_audio.join();
	th_telemetry.join();

	CloseHandle(g_shutdown_event);

	return 0;
}