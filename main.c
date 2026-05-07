#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <stdio.h>
#include <stdint.h>

#define OVY_CENTER_X 100
#define OVY_CENTER_Y 100
#define OVY_WIDTH 300
#define OVY_HEIGHT 100
#define OVY_NR_BINS 20

static int g_bins[OVY_NR_BINS] = { 0 };

static void Animate(uint32_t* px)
{
	size_t bin_width = OVY_WIDTH / OVY_NR_BINS;

	for (int i = 0; i < OVY_NR_BINS; i++)
	{
		g_bins[i] = 0.8 * g_bins[i] + (rand() % OVY_HEIGHT) * 0.2;
		//g_bins[i] = 20;
	}

	for (size_t y = 0; y < OVY_HEIGHT; y++)
	{
		for (size_t x = 0; x < OVY_WIDTH; x++)
		{
			size_t bin = x / bin_width;
			if (y < OVY_HEIGHT - g_bins[bin])
			{
				px[x + y * OVY_WIDTH] = 0;
			}
			else
			{
				px[x + y * OVY_WIDTH] = (0x00FF0000);
			}
		}
	}
}

int main(void)
{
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
		OVY_CENTER_X,
		OVY_CENTER_Y,
		OVY_WIDTH,
		OVY_HEIGHT,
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
	bmi.bmiHeader.biWidth = OVY_WIDTH;
	bmi.bmiHeader.biHeight = -OVY_HEIGHT; // top-down bitmap
	bmi.bmiHeader.biPlanes = 1;
	bmi.bmiHeader.biBitCount = 32;
	bmi.bmiHeader.biCompression = BI_RGB;

	void* bits = NULL;
	HBITMAP hBitmap = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
	SelectObject(memDC, hBitmap);

	POINT srcPos = { 0, 0 };
	SIZE size = { OVY_WIDTH, OVY_HEIGHT };
	POINT winPos = { OVY_CENTER_X, OVY_CENTER_Y };

	BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };

	while (1)
	{
		Animate(bits);
		UpdateLayeredWindow(hwnd, screenDC, &winPos, &size, memDC, &srcPos, 0, &bf, ULW_ALPHA);
		Sleep(20);
	}

	DeleteObject(hBitmap);
	DeleteDC(memDC);
	ReleaseDC(NULL, screenDC);

	return 0;
}