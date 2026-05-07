#include <Windows.h>

#include <cstdio>
#include <cstdint>
#include <mmdeviceapi.h>
#include <Audioclient.h>
#include <avrt.h>
#include <cmath>
#include <cassert>

#include <fftw3.h>

#define OVY_NR_BINS 128
#define FFT_SIZE (OVY_NR_BINS * 2)

static float g_bins[OVY_NR_BINS] = { 0 };

static float* g_fftIn = NULL;
static fftwf_complex* g_fftOut = NULL;
fftwf_plan g_fftPlan;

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

	g_fftIn = (float*)fftwf_malloc(sizeof(float) * FFT_SIZE);
	g_fftOut = (fftwf_complex*)fftwf_malloc(sizeof(fftwf_complex) * FFT_SIZE);
	g_fftPlan = fftwf_plan_dft_r2c_1d(FFT_SIZE, g_fftIn, g_fftOut, FFTW_MEASURE);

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


			Animate((uint32_t*)bits, ovy_w, ovy_h);
			
			capture->ReleaseBuffer(numFrames);
			UpdateLayeredWindow(hwnd, screenDC, &winPos, &size, memDC, &srcPos, 0, &bf, ULW_ALPHA);
		}

		Sleep(1);
	}

	DeleteObject(hBitmap);
	DeleteDC(memDC);
	ReleaseDC(NULL, screenDC);

	fftwf_destroy_plan(g_fftPlan);
	fftwf_free(g_fftIn);
	g_fftIn = NULL;
	fftwf_free(g_fftOut);
	g_fftOut = NULL;

	return 0;
}