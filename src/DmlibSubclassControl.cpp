// SPDX-License-Identifier: MPL-2.0

/*
 * Copyright (c) 2025-2026 ozone10
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// This file is part of darkmodelib library.


#include "StdAfx.h"

#include "DmlibSubclassControl.h"

#include <windows.h>

#include <uxtheme.h>
#include <vsstyle.h>
#include <vssym32.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstring>
#include <memory>

#if defined(_DARKMODELIB_CUSTOM_MEM) && (_DARKMODELIB_CUSTOM_MEM == 0x002)
#include "MemoryHelper.h"
#else
#include <string>
#endif

#include "Darkmodelib.h"

#include "DmlibDpi.h"
#include "DmlibGlyph.h"
#include "DmlibHook.h"
#include "DmlibPaintHelper.h"
#include "DmlibSubclass.h"

#include "MemoryHelperDef.h"

#ifdef __GNUC__
static constexpr int CP_DROPDOWNITEM = 9; // for some reason mingw use only enum up to 8
#endif

/**
 * @brief Draws checkbox or radio buttons glyph.
 *
 * Simulates `::DrawThemeBackground`. Intended for Windows 10.
 *
 * @param[in]   hdc         Device context for drawing.
 * @param[in]   iPartId     Part ID (`BP_CHECKBOX`, `BP_RADIOBUTTON`, etc.).
 * @param[in]   iStateId    State ID (`CBS_CHECKEDHOT`, `RBS_UNCHECKEDNORMAL`, etc.).
 * @param[in]   rect        Coordinates where to draw.
 *
 * @see renderButton()
 */
static bool drawCheckRadioGlyph(HDC hdc, int iPartId, int iStateId, const RECT& rect) noexcept
{
	if (hdc == nullptr || (iPartId != BP_CHECKBOX && iPartId != BP_RADIOBUTTON))
	{
		return false;
	}

	const int savedDC = ::SaveDC(hdc);
	if (savedDC == 0)
	{
		return false;
	}

	// Restores selected GDI objects and colors on each return
	const struct DCState
	{
		HDC m_hdc = nullptr;
		int m_savedDC = 0;

		explicit DCState(HDC hdc, int saved) noexcept
			: m_hdc(hdc), m_savedDC(saved)
		{}

		DCState(const DCState&) = delete;
		DCState& operator=(const DCState&) = delete;
		DCState(DCState&&) = delete;
		DCState& operator=(DCState&&) = delete;

		~DCState()
		{
			::RestoreDC(m_hdc, m_savedDC);
		}
	} restoreDC{ hdc, savedDC };

	bool checked = false;
	bool mixed = false;
	COLORREF color = 0;

	// Corresponding RBS_* constants have the same numeric values as CBS_* states.
	switch (iStateId)
	{
		case CBS_UNCHECKEDNORMAL:
		{
			color = dmlib::getTextColor();
			break;
		}

		case CBS_CHECKEDNORMAL:
		{
			color = dmlib::getTextColor();
			checked = true;
			break;
		}

		case CBS_MIXEDNORMAL:
		{
			color = dmlib::getTextColor();
			mixed = true;
			break;
		}

		case CBS_UNCHECKEDHOT:
		case CBS_UNCHECKEDPRESSED:
		{
			color = dmlib::getLinkTextColor();
			break;
		}

		case CBS_CHECKEDHOT:
		case CBS_CHECKEDPRESSED:
		{
			color = dmlib::getLinkTextColor();
			checked = true;
			break;
		}

		case CBS_MIXEDHOT:
		case CBS_MIXEDPRESSED:
		{
			color = dmlib::getLinkTextColor();
			mixed = true;
			break;
		}

		case CBS_UNCHECKEDDISABLED:
		{
			color = dmlib::getDisabledTextColor();
			break;
		}

		case CBS_CHECKEDDISABLED:
		{
			color = dmlib::getDisabledTextColor();
			checked = true;
			break;
		}

		case CBS_MIXEDDISABLED:
		{
			color = dmlib::getDisabledTextColor();
			mixed = true;
			break;
		}

		default:
		{
			return false;
		}
	}

	const int width = rect.right - rect.left;
	const int height = rect.bottom - rect.top;
	const auto side = std::min<int>(width, height);

	if (side <= 0)
	{
		return false;
	}

	// Glyph is a square in the middle of the rectangle
	const int x = rect.left + ((width - side) / 2);
	const int y = rect.top + ((height - side) / 2);

	// Space between the outline and the inner mark
	const auto inset = std::max<int>(3, side / 4);

	::SetDCBrushColor(hdc, color);
	::SetDCPenColor(hdc, color);

	::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
	::SelectObject(hdc, ::GetStockObject(DC_PEN));

	if (iPartId == BP_RADIOBUTTON)
	{
		::Ellipse(hdc, x, y, x + side, y + side);

		if (checked)
		{
			::SelectObject(hdc, ::GetStockObject(DC_BRUSH));
			::Ellipse(hdc, x + inset, y + inset, x + side - inset, y + side - inset);
		}
	}
	else // checkbox
	{
		::Rectangle(hdc, x, y, x + side, y + side);

		if (mixed) // horizontal dash
		{
			const auto dashWidth = std::max<int>(1, side - (2 * inset));
			const auto dashHeight = std::max<int>(1, dashWidth / 4);
			const int dashTop = y + ((side - dashHeight) / 2);

			::SelectObject(hdc, ::GetStockObject(DC_BRUSH));
			::Rectangle(hdc, x + inset, dashTop, x + inset + dashWidth, dashTop + dashHeight);
		}
		else if (checked) // cross
		{
			const int sideHalf = (side / 2);

			const int cx = x + sideHalf;
			const int cy = y + sideHalf;
			const int half = sideHalf - inset;
			const auto penWidth = std::max<int>(2, side / 8);

			const auto hPen = dmlib_paint::GdiObject{ hdc, ::CreatePen(PS_SOLID, penWidth, color) };

			::MoveToEx(hdc, cx - half, cy - half, nullptr);
			::LineTo(hdc, cx + half, cy + half);

			::MoveToEx(hdc, cx + half, cy - half, nullptr);
			::LineTo(hdc, cx - half, cy + half);
		}
	}

	return true;
}

/**
 * @brief Gets text format flags for a checkbox, radio, or tri-state button.
 *
 * @param[in]   isMultiline     Whether text can be wrapped to multiple lines.
 * @param[in]   isCenter        Whether text is centered horizontally.
 * @param[in]   isRight         Whether text is aligned to the right, ignored if `isCenter` is `true`.
 * @param[in]   uiState         UI state flags from `WM_QUERYUISTATE`.
 * @return Combination of `DT_*` flags for `DrawThemeTextEx`.
 *
 * @see renderButton()
 */
[[nodiscard]] static DWORD getButtonTextFlags(
	bool isMultiline,
	bool isCenter,
	bool isRight,
	DWORD uiState
) noexcept
{
	DWORD dtFlags = DT_LEFT;
	if (isMultiline)
	{
		dtFlags |= DT_WORDBREAK;
	}
	else
	{
		dtFlags |= DT_SINGLELINE;
	}

	if (isCenter)
	{
		dtFlags |= DT_CENTER;
	}
	else if (isRight)
	{
		dtFlags |= DT_RIGHT;
	}

	// hide prefix
	if ((uiState & UISF_HIDEACCEL) == UISF_HIDEACCEL)
	{
		dtFlags |= DT_HIDEPREFIX;
	}

	return dtFlags;
}

/**
 * @brief Draws a themed owner drawn checkbox, radio, or tri-state button (excluding push-like buttons).
 *
 * Internally used by @ref paintButton to draw visual elements such as checkbox glyphs
 * or radio indicators alongside styled text. Not used for buttons with `BS_PUSHLIKE`,
 * which require different handling and theming logic.
 *
 * - Retrieves themed or fallback font for consistent appearance.
 * - Handles alignment, word wrapping, and prefix visibility per style flags.
 * - Places glyph on the right side for `BS_LEFTTEXT` and `WS_EX_RIGHT`.
 * - Draws themed background and glyph using `DrawThemeBackground`.
 * - Uses themed text drawing and applies focus cue when needed.
 *
 * @param[in]   hWnd        Handle to the button control.
 * @param[in]   hdc         Device context for drawing.
 * @param[in]   hTheme      Active visual style theme handle.
 * @param[in]   iPartId     Part ID (`BP_CHECKBOX`, `BP_RADIOBUTTON`, etc.).
 * @param[in]   iStateId    State ID (`CBS_CHECKEDHOT`, `RBS_UNCHECKEDNORMAL`, etc.).
 *
 * @see paintButton()
 */
static void renderButton(
	HWND hWnd,
	HDC hdc,
	HTHEME hTheme,
	int iPartId,
	int iStateId
) DMLIB_BUF_NOEXCEPT
{
	// Font part

	HFONT hFont = nullptr;
	bool isFontCreated = false;
	LOGFONT lf{};
	if (SUCCEEDED(::GetThemeFont(hTheme, hdc, iPartId, iStateId, TMT_FONT, &lf)))
	{
		hFont = ::CreateFontIndirectW(&lf);
		isFontCreated = true;
	}

	if (hFont == nullptr)
	{
		hFont = reinterpret_cast<HFONT>(::SendMessage(hWnd, WM_GETFONT, 0, 0));
		isFontCreated = false;
	}

	const auto holdFont = dmlib_paint::GdiObject{ hdc, hFont, !isFontCreated };

	// Style part

	const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
	const bool isExRight = (::GetWindowLongPtr(hWnd, GWL_EXSTYLE) & WS_EX_RIGHT) == WS_EX_RIGHT;
	const bool isMultiline = (nStyle & BS_MULTILINE) == BS_MULTILINE;
	const bool isCenter = (nStyle & BS_CENTER) == BS_CENTER;
	const bool isRight = !isCenter && (isExRight || (nStyle & BS_RIGHT) == BS_RIGHT);
	const bool isBoxRight = isExRight || (nStyle & BS_LEFTTEXT) == BS_LEFTTEXT;
	// `BS_VCENTER` is combination of `BS_TOP` and `BS_BOTTOM`, also it is default if none is used
	const bool isTop = (nStyle & BS_VCENTER) == BS_TOP;
	const bool isBottom = (nStyle & BS_VCENTER) == BS_BOTTOM;

	const auto uiState = static_cast<DWORD>(::SendMessage(hWnd, WM_QUERYUISTATE, 0, 0));
	const DWORD dtFlags = getButtonTextFlags(isMultiline, isCenter, isRight, uiState);

	// Text and box part

	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);

	const auto bufferLen = static_cast<size_t>(::GetWindowTextLengthW(hWnd));
	auto buffer = DMLIB_BUF_WSTRING(bufferLen + 1, L'\0');
	::GetWindowTextW(hWnd, buffer.data(), static_cast<int>(buffer.length()));

	SIZE szBox{};
	::GetThemePartSize(hTheme, hdc, iPartId, iStateId, nullptr, TS_DRAW, &szBox);

	RECT rcText{};
	::GetThemeBackgroundContentRect(hTheme, hdc, iPartId, iStateId, &rcClient, &rcText);

	// offset from the top for item with specified height
	auto getOffsetY = [&](LONG cyItem) noexcept -> LONG
	{
		if (isTop)
		{
			return 0;
		}
		const LONG cySpace = rcText.bottom - rcText.top - cyItem;
		return isBottom ? cySpace : (cySpace / 2);
	};

	RECT rcBackground{ rcClient };
	rcBackground.top += getOffsetY(szBox.cy);
	rcBackground.bottom = rcBackground.top + szBox.cy;

	static constexpr LONG gap = 3; // between box and text
	if (isBoxRight)
	{
		rcBackground.left = rcBackground.right - szBox.cx;
		rcText.right = rcBackground.left - gap;
	}
	else
	{
		rcBackground.right = rcBackground.left + szBox.cx;
		rcText.left = rcBackground.right + gap;
	}

	// Vertical alignment flags for text have no effect with multiline text,
	// so text is always drawn from the top of its rectangle.
	// Alignment flags must not be used to get text size.
	DTTOPTS dttoCalc{};
	dttoCalc.dwSize = sizeof(DTTOPTS);
	dttoCalc.dwFlags = DTT_CALCRECT;

	RECT rcCalc{ rcText };
	const DWORD dtCalcFlags = (dtFlags & ~static_cast<DWORD>(DT_CENTER | DT_RIGHT)) | DT_CALCRECT;
	::DrawThemeTextEx(hTheme, hdc, iPartId, iStateId, buffer.c_str(), -1, dtCalcFlags, &rcCalc, &dttoCalc);
	const SIZE szText{ rcCalc.right - rcCalc.left, rcCalc.bottom - rcCalc.top };

	if (const LONG offsetTextY = getOffsetY(szText.cy);
		!isMultiline || offsetTextY > 0) // first line of multiline text must be always visible
	{
		rcText.top += offsetTextY;
	}

	::DrawThemeParentBackground(hWnd, hdc, &rcClient);

	if (dmlib::isAtLeastWindows11() || !drawCheckRadioGlyph(hdc, iPartId, iStateId, rcBackground))
	{
		::DrawThemeBackground(hTheme, hdc, iPartId, iStateId, &rcBackground, nullptr); // draw box
	}

	DTTOPTS dtto{};
	dtto.dwSize = sizeof(DTTOPTS);
	dtto.dwFlags = DTT_TEXTCOLOR;
	dtto.crText = (::IsWindowEnabled(hWnd) == FALSE) ? dmlib::getDisabledTextColor() : dmlib::getTextColor();

	::DrawThemeTextEx(hTheme, hdc, iPartId, iStateId, buffer.c_str(), -1, dtFlags, &rcText, &dtto);

	// Focus rect

	const auto nState = static_cast<DWORD>(::SendMessage(hWnd, BM_GETSTATE, 0, 0));
	if (((nState & BST_FOCUS) == BST_FOCUS) && ((uiState & UISF_HIDEFOCUS) != UISF_HIDEFOCUS))
	{
		LONG textLeft = rcText.left;
		if (isCenter)
		{
			textLeft += (rcText.right - rcText.left - szText.cx) / 2;
		}
		else if (isRight)
		{
			textLeft = rcText.right - szText.cx;
		}
		const RECT rcFocus{ textLeft - 1, rcText.top, textLeft + szText.cx + 1, rcText.top + szText.cy + 1 };
		::DrawFocusRect(hdc, &rcFocus);
	}
}

/**
 * @brief Gets state ID of an unchecked checkbox, radio, or tri-state button.
 *
 * Corresponding `RBS_*` constants have the same numeric values as `CBS_*` states.
 *
 * @param[in]   hWnd    Handle to the checkbox or radio button control.
 * @param[in]   nState  Button state flags from `BM_GETSTATE`.
 * @return State ID (`CBS_UNCHECKEDNORMAL`, `CBS_UNCHECKEDHOT`, etc.).
 *
 * @see paintButton()
 */
[[nodiscard]] static int getUncheckedStateId(HWND hWnd, DWORD nState) noexcept
{
	if (::IsWindowEnabled(hWnd) == FALSE)
	{
		return CBS_UNCHECKEDDISABLED;
	}

	if ((nState & BST_PUSHED) == BST_PUSHED)
	{
		return CBS_UNCHECKEDPRESSED;
	}

	if ((nState & BST_HOT) == BST_HOT)
	{
		return CBS_UNCHECKEDHOT;
	}

	return CBS_UNCHECKEDNORMAL;
}

/**
 * @brief Paints a checkbox, radio, or tri-state button with state-based visuals.
 *
 * Determines the appropriate themed part and state ID based on the control's
 * style (e.g. `BS_CHECKBOX`, `BS_RADIOBUTTON`) and current button state flags
 * such as `BST_CHECKED`, `BST_PUSHED`, or `BST_HOT`.
 *
 * Paint logic:
 * - Uses buffered animation (if available) to smoothly transition between states.
 * - Falls back to direct drawing via @ref renderButton if animation is not used.
 * - Internally updates the `buttonData.m_iStateID` to preserve the last rendered state.
 * - Not used for `BS_PUSHLIKE` buttons.
 *
 * @param[in]       hWnd        Handle to the checkbox or radio button control.
 * @param[in]       hdc         Device context used for drawing.
 * @param[in,out]   buttonData  Theming and state info, including current theme and last state.
 *
 * @see renderButton()
 */
static void paintButton(HWND hWnd, HDC hdc, dmlib_subclass::ButtonData& buttonData) DMLIB_BUF_NOEXCEPT
{
	const auto& hTheme = buttonData.m_themeData.getHTheme();

	const auto nState = static_cast<DWORD>(::SendMessage(hWnd, BM_GETSTATE, 0, 0));
	const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
	const auto nBtnStyle = nStyle & BS_TYPEMASK;

	int iPartID = 0;
	int iStateID = 0;

	static constexpr int checkedOffset = 4;
	static constexpr int mixedOffset = 8;

	// Get style
	switch (nBtnStyle)
	{
		case BS_CHECKBOX:
		case BS_AUTOCHECKBOX:
		case BS_3STATE:
		case BS_AUTO3STATE:
		{
			iPartID = BP_CHECKBOX;
			iStateID = getUncheckedStateId(hWnd, nState);

			if ((nState & BST_CHECKED) == BST_CHECKED)
			{
				iStateID += checkedOffset;
			}
			else if ((nState & BST_INDETERMINATE) == BST_INDETERMINATE)
			{
				iStateID += mixedOffset;
			}

			break;
		}

		case BS_RADIOBUTTON:
		case BS_AUTORADIOBUTTON:
		{
			iPartID = BP_RADIOBUTTON;
			iStateID = getUncheckedStateId(hWnd, nState);

			if ((nState & BST_CHECKED) == BST_CHECKED)
			{
				iStateID += checkedOffset;
			}

			break;
		}

		default: // should never happen
		{
			iPartID = BP_CHECKBOX;
			iStateID = CBS_UNCHECKEDDISABLED;
			break;
		}
	}

	if (!dmlib_paint::isAnimationEnabled())
	{
		renderButton(hWnd, hdc, hTheme, iPartID, iStateID);
		buttonData.m_iStateID = iStateID;
		return;
	}

	if (::BufferedPaintRenderAnimation(hWnd, hdc) == TRUE)
	{
		return;
	}

	// Animation part - hover transition

	BP_ANIMATIONPARAMS animParams{};
	animParams.cbSize = sizeof(BP_ANIMATIONPARAMS);
	animParams.style = BPAS_LINEAR;
	if (iStateID != buttonData.m_iStateID)
	{
		::GetThemeTransitionDuration(hTheme, iPartID, buttonData.m_iStateID, iStateID, TMT_TRANSITIONDURATIONS, &animParams.dwDuration);
	}

	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);

	HDC hdcFrom = nullptr;
	HDC hdcTo = nullptr;
	if (HANIMATIONBUFFER hbpAnimation = ::BeginBufferedAnimation(hWnd, hdc, &rcClient, BPBF_COMPATIBLEBITMAP, nullptr, &animParams, &hdcFrom, &hdcTo);
		hbpAnimation != nullptr)
	{
		if (hdcFrom != nullptr)
		{
			renderButton(hWnd, hdcFrom, hTheme, iPartID, buttonData.m_iStateID);
		}
		if (hdcTo != nullptr)
		{
			renderButton(hWnd, hdcTo, hTheme, iPartID, iStateID);
		}

		buttonData.m_iStateID = iStateID;
		::EndBufferedAnimation(hbpAnimation, TRUE);
	}
	else
	{
		renderButton(hWnd, hdc, hTheme, iPartID, iStateID);
		buttonData.m_iStateID = iStateID;
	}
}

/**
 * @brief Window subclass procedure for themed owner drawn checkbox, radio, and tri-state buttons.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   ButtonData instance.
 * @return LRESULT Result of message processing.
 *
 * @see paintButton()
 * @see dmlib::setCheckboxOrRadioBtnCtrlSubclass()
 * @see dmlib::removeCheckboxOrRadioBtnCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::ButtonSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) DMLIB_BUF_NOEXCEPT
{
	auto* pButtonData = reinterpret_cast<ButtonData*>(dwRefData);
	auto& themeData = pButtonData->m_themeData;

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, ButtonSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<ButtonData>(pButtonData);
			u_ptrData.reset();
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled() || !themeData.ensureTheme(hWnd))
			{
				break;
			}
			return TRUE;
		}

		case WM_PRINTCLIENT:
		case WM_PAINT:
		{
			if (!dmlib::isEnabled() || !themeData.ensureTheme(hWnd))
			{
				break;
			}

			PAINTSTRUCT ps{};
			auto hdc = reinterpret_cast<HDC>(wParam);
			if (hdc == nullptr)
			{
				hdc = ::BeginPaint(hWnd, &ps);
			}

			paintButton(hWnd, hdc, *pButtonData);

			if (ps.hdc != nullptr)
			{
				::EndPaint(hWnd, &ps);
			}

			return 0;
		}

		case WM_DPICHANGED_AFTERPARENT:
		{
			themeData.closeTheme();
			if (pButtonData->m_isSizeSet)
			{
				// szBtn is changed in Button_GetIdealSize so const should not be used,
				// but it is used to silence C26496 - The variable 'szBtn' is assigned only once, mark it as const.
				if (const SIZE szBtn{};
					Button_GetIdealSize(hWnd, &szBtn) == TRUE)
				{
					const UINT dpi = dmlib_dpi::GetDpiForParent(hWnd);
					const int cx = std::min<LONG>(szBtn.cx, dmlib_dpi::scale(pButtonData->m_szBtn.cx, dpi));
					const int cy = std::min<LONG>(szBtn.cy, dmlib_dpi::scale(pButtonData->m_szBtn.cy, dpi));
					::SetWindowPos(hWnd, nullptr, 0, 0, cx, cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
				}
			}
			return 0;
		}

		case WM_THEMECHANGED:
		{
			themeData.closeTheme();
			break;
		}

		case WM_SIZE:
		case WM_DESTROY:
		{
			if (dmlib_paint::isAnimationEnabled())
			{
				::BufferedPaintStopAllAnimations(hWnd);
			}
			break;
		}

		case WM_ENABLE:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			// Skip the button's normal wndproc so it won't redraw out of wm_paint
			const auto retVal = ::DefWindowProcW(hWnd, uMsg, wParam, lParam);
			::InvalidateRect(hWnd, nullptr, FALSE);
			return retVal;
		}

		case WM_UPDATEUISTATE:
		{
			if ((HIWORD(wParam) & (UISF_HIDEACCEL | UISF_HIDEFOCUS)) != 0)
			{
				::InvalidateRect(hWnd, nullptr, FALSE);
			}
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Repaints divider and glyph of a disabled split button.
 *
 * System paints disabled divider and glyph with highlight suitable only for light background.
 * They are replaced with subdued divider and glyph of the same button painted as enabled,
 * so size, position, and custom glyph or image are always same as for the enabled button.
 *
 * @param[in]       hWnd        Handle to the split button control.
 * @param[in]       hdc         Device context with already painted button.
 * @param[in]       rcClient    Client rectangle of the button.
 * @param[in,out]   btnData     Theme handle and buffers.
 *
 * @see paintDisabledSplitButton()
 */
static void paintDisabledSplitPart(HWND hWnd, HDC hdc, const RECT& rcClient, dmlib_subclass::SplitButtonData& btnData) noexcept
{
	const auto& hTheme = btnData.m_themeData.getHTheme();

	BUTTON_SPLITINFO splitInfo{};
	splitInfo.mask = BCSIF_STYLE | BCSIF_SIZE;
	RECT rcSplit{};
	if (Button_GetSplitInfo(hWnd, &splitInfo) == FALSE
		|| FAILED(::GetThemeBackgroundContentRect(hTheme, hdc, BP_PUSHBUTTON, PBS_DISABLED, &rcClient, &rcSplit)))
	{
		return;
	}

	const LONG cxSplit = splitInfo.size.cx + 1; // glyph with divider
	if ((splitInfo.uSplitStyle & BCSS_ALIGNLEFT) == BCSS_ALIGNLEFT)
	{
		rcSplit.right = std::min(rcSplit.right, rcClient.left + cxSplit);
	}
	else
	{
		rcSplit.left = std::max(rcSplit.left, rcClient.right - cxSplit);
	}

	if (::IsRectEmpty(&rcSplit) == TRUE || !btnData.m_bufferSplit.ensureBuffer(hdc, rcClient))
	{
		return;
	}

	const auto& hdcSplit = btnData.m_bufferSplit.getHMemDC();

	btnData.m_isStyleChanging = true;
	const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
	::SetWindowLongPtr(hWnd, GWL_STYLE, nStyle & ~WS_DISABLED);
	::DefSubclassProc(hWnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(hdcSplit), PRF_CLIENT);
	::SetWindowLongPtr(hWnd, GWL_STYLE, nStyle);
	btnData.m_isStyleChanging = false;

	::DrawThemeBackground(hTheme, hdc, BP_PUSHBUTTON, PBS_DISABLED, &rcClient, &rcSplit);

	static constexpr BYTE alpha = 128;
	static constexpr BLENDFUNCTION blendFn{ AC_SRC_OVER, 0, alpha, 0 };
	const int width = rcSplit.right - rcSplit.left;
	const int height = rcSplit.bottom - rcSplit.top;
	::GdiAlphaBlend(hdc, rcSplit.left, rcSplit.top, width, height, hdcSplit, rcSplit.left, rcSplit.top, width, height, blendFn);
}

/**
 * @brief Paints a disabled split button for dark mode.
 *
 * Whole button is painted by the system, only the split part is then corrected.
 *
 * @param[in]       hWnd        Handle to the split button control.
 * @param[in]       hdc         Device context to draw into.
 * @param[in,out]   btnData     Theme handle and buffers.
 *
 * @see paintDisabledSplitPart()
 */
static void paintDisabledSplitButton(HWND hWnd, HDC hdc, dmlib_subclass::SplitButtonData& btnData) noexcept
{
	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);

	if (!btnData.m_bufferData.ensureBuffer(hdc, rcClient))
	{
		::DefSubclassProc(hWnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(hdc), PRF_CLIENT);
		return;
	}

	const auto& hMemDC = btnData.m_bufferData.getHMemDC();
	::DefSubclassProc(hWnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(hMemDC), PRF_CLIENT);
	paintDisabledSplitPart(hWnd, hMemDC, rcClient, btnData);
	::BitBlt(hdc, 0, 0, rcClient.right, rcClient.bottom, hMemDC, 0, 0, SRCCOPY);
}

/**
 * @brief Checks whether the button is a disabled split button which needs corrected painting.
 *
 * @param[in] hWnd Handle to the button control.
 * @return `true` if the button is a disabled split button and dark mode is used.
 */
[[nodiscard]] static bool needsDisabledSplitPaint(HWND hWnd) noexcept
{
	const auto nBtnStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE) & BS_TYPEMASK;
	return (nBtnStyle == BS_SPLITBUTTON || nBtnStyle == BS_DEFSPLITBUTTON)
		&& ::IsWindowEnabled(hWnd) == FALSE
		&& dmlib::isEnabled()
		&& dmlib::isThemeDark();
}

/**
 * @brief Window subclass procedure for split buttons.
 *
 * Only disabled split buttons in dark mode are painted, everything else is handled by the system.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   SplitButtonData instance.
 * @return LRESULT Result of message processing.
 *
 * @see paintDisabledSplitButton()
 */
LRESULT CALLBACK dmlib_subclass::SplitButtonSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) noexcept
{
	auto* pBtnData = reinterpret_cast<SplitButtonData*>(dwRefData);
	auto& themeData = pBtnData->m_themeData;

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, SplitButtonSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<SplitButtonData>(pBtnData);
			u_ptrData.reset();
			break;
		}

		case WM_PRINTCLIENT:
		case WM_PAINT:
		{
			if (!needsDisabledSplitPaint(hWnd) || !themeData.ensureTheme(hWnd))
			{
				break;
			}

			PAINTSTRUCT ps{};
			auto hdc = reinterpret_cast<HDC>(wParam);
			if (hdc == nullptr)
			{
				hdc = ::BeginPaint(hWnd, &ps);
			}

			paintDisabledSplitButton(hWnd, hdc, *pBtnData);

			if (ps.hdc != nullptr)
			{
				::EndPaint(hWnd, &ps);
			}

			return 0;
		}

		case WM_ENABLE:
		{
			if (needsDisabledSplitPaint(hWnd))
			{
				// Disabled button should not stay hot, it would affect color of the split part
				::DefSubclassProc(hWnd, WM_MOUSELEAVE, 0, 0);
			}
			break;
		}

		case WM_SETTEXT:
		case WM_UPDATEUISTATE:
		{
			// The system paints the button directly, out of WM_PAINT, so it is corrected immediately
			const auto retVal = ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
			if (needsDisabledSplitPaint(hWnd))
			{
				::RedrawWindow(hWnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
			}
			return retVal;
		}

		case WM_STYLECHANGING:
		case WM_STYLECHANGED:
		{
			if (pBtnData->m_isStyleChanging)
			{
				return 0;
			}
			break;
		}

		case WM_DPICHANGED_AFTERPARENT:
		case WM_THEMECHANGED:
		{
			themeData.closeTheme();
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Paints a group box frame and text with custom colors.
 *
 * Handles drawing a themed group box with optional centered text, styled borders,
 * and font fallback. If a caption text is present, the frame is clipped to avoid overdrawing
 * behind the text. The function adapts layout for both centered and left-aligned titles.
 *
 * Paint logic:
 * - Determines current visual state (`GBS_DISABLED`, `GBS_NORMAL`).
 * - Retrieves themed font via `GetThemeFont` or falls back to dialog font.
 * - Measures caption text, computes layout and exclusion for frame clipping.
 * - Paints the outer rounded frame via @ref dmlib::paintRoundFrameRect
 *   using `dmlib::getEdgePen()`.
 * - Restores clip region and draws text using `DrawThemeTextEx` with custom colors.
 *
 * @param[in]   hWnd        Handle to the group box control.
 * @param[in]   hdc         Device context to draw into.
 * @param[in]   buttonData  Reference to the theming and state info (theme handle).
 *
 * @note Ensures proper cleanup of temporary GDI objects (font, clip region).
 *
 * @see dmlib::paintRoundFrameRect()
 */
static void paintGroupbox(HWND hWnd, HDC hdc, const dmlib_subclass::ButtonData& buttonData) DMLIB_BUF_NOEXCEPT
{
	const auto& hTheme = buttonData.m_themeData.getHTheme();

	// Style part

	const bool isDisabled = ::IsWindowEnabled(hWnd) == FALSE;
	static constexpr int iPartID = BP_GROUPBOX;
	const int iStateID = isDisabled ? GBS_DISABLED : GBS_NORMAL;

	// Font part

	bool isFontCreated = false;
	HFONT hFont = nullptr;
	LOGFONT lf{};
	if (SUCCEEDED(::GetThemeFont(hTheme, hdc, iPartID, iStateID, TMT_FONT, &lf)))
	{
		hFont = ::CreateFontIndirectW(&lf);
		isFontCreated = true;
	}

	if (hFont == nullptr)
	{
		hFont = reinterpret_cast<HFONT>(::SendMessage(hWnd, WM_GETFONT, 0, 0));
		isFontCreated = false;
	}

	const auto holdFont = dmlib_paint::GdiObject{ hdc, hFont, !isFontCreated };

	// Text rectangle part

	DMLIB_BUF_WSTRING buffer;
	const auto bufferLen = static_cast<size_t>(::GetWindowTextLengthW(hWnd));
	if (bufferLen > 0)
	{
		buffer.resize(bufferLen + 1, L'\0');
		::GetWindowTextW(hWnd, buffer.data(), static_cast<int>(buffer.length()));
	}

	const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
	const bool isCenter = (nStyle & BS_CENTER) == BS_CENTER;
	const bool isRight = !isCenter && (nStyle & BS_RIGHT) == BS_RIGHT;

	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);

	rcClient.bottom -= 1;

	RECT rcText{ rcClient };
	RECT rcBackground{ rcClient };
	if (!buffer.empty())
	{
		// `::GetTextExtentPoint32W` would also count prefix characters ("&")
		RECT rcExtent{};
		::DrawText(hdc, buffer.c_str(), -1, &rcExtent, DT_CALCRECT | DT_LEFT | DT_SINGLELINE);
		const LONG cxText = rcExtent.right - rcExtent.left;
		const LONG cyText = rcExtent.bottom - rcExtent.top;

		static constexpr LONG margin = 7;
		static constexpr LONG padding = 2;

		LONG posX = margin;
		if (isCenter)
		{
			posX = (rcClient.right - rcClient.left - cxText) / 2;
		}
		else if (isRight)
		{
			posX = rcClient.right - rcClient.left - cxText - padding - margin;
		}

		rcBackground.top += cyText / 2;
		rcText.left += posX;
		rcText.bottom = rcText.top + cyText;
		rcText.right = rcText.left + cxText + (padding * 2);

		::ExcludeClipRect(hdc, rcText.left, rcText.top, rcText.right, rcText.bottom);
	}
	else // There is no text, use "M" to get metrics to move top edge down
	{
		SIZE szText{};
		::GetTextExtentPoint32W(hdc, L"M", 1, &szText);
		rcBackground.top += szText.cy / 2;
	}

	RECT rcContent = rcBackground;
	::GetThemeBackgroundContentRect(hTheme, hdc, BP_GROUPBOX, iStateID, &rcBackground, &rcContent);
	::ExcludeClipRect(hdc, rcContent.left, rcContent.top, rcContent.right, rcContent.bottom);

	dmlib_paint::paintFrameRect(hdc, rcBackground, dmlib::getEdgePen()); // main frame

	::SelectClipRgn(hdc, nullptr);

	// Text part

	if (!buffer.empty())
	{
		::InflateRect(&rcText, -2, 0);

		DTTOPTS dtto{};
		dtto.dwSize = sizeof(DTTOPTS);
		dtto.dwFlags = DTT_TEXTCOLOR;
		dtto.crText = isDisabled ? dmlib::getDisabledTextColor() : dmlib::getTextColor();

		DWORD dtFlags = isCenter ? DT_CENTER : DT_LEFT;

		if (::SendMessage(hWnd, WM_QUERYUISTATE, 0, 0) != 0) // NULL
		{
			dtFlags |= DT_HIDEPREFIX;
		}

		::DrawThemeTextEx(hTheme, hdc, BP_GROUPBOX, iStateID, buffer.c_str(), -1, dtFlags | DT_SINGLELINE, &rcText, &dtto);
	}
}

/**
 * @brief Window subclass procedure for owner drawn groupbox button control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   ButtonData instance.
 * @return LRESULT Result of message processing.
 *
 * @see paintGroupbox()
 * @see dmlib::setGroupboxCtrlSubclass()
 * @see dmlib::removeGroupboxCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::GroupboxSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) DMLIB_BUF_NOEXCEPT
{
	auto* pButtonData = reinterpret_cast<ButtonData*>(dwRefData);
	auto& themeData = pButtonData->m_themeData;

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, GroupboxSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<ButtonData>(pButtonData);
			u_ptrData.reset();
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled() || !themeData.ensureTheme(hWnd))
			{
				break;
			}
			return TRUE;
		}

		case WM_PRINTCLIENT:
		case WM_PAINT:
		{
			if (!dmlib::isEnabled() || !themeData.ensureTheme(hWnd))
			{
				break;
			}

			PAINTSTRUCT ps{};
			auto hdc = reinterpret_cast<HDC>(wParam);
			if (hdc == nullptr)
			{
				hdc = ::BeginPaint(hWnd, &ps);
			}

			paintGroupbox(hWnd, hdc, *pButtonData);

			if (ps.hdc != nullptr)
			{
				::EndPaint(hWnd, &ps);
			}

			return 0;
		}

		case WM_DPICHANGED_AFTERPARENT:
		{
			themeData.closeTheme();
			return 0;
		}

		case WM_THEMECHANGED:
		{
			themeData.closeTheme();
			break;
		}

		case WM_ENABLE:
		{
			::RedrawWindow(hWnd, nullptr, nullptr, RDW_INVALIDATE);
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Retrieves the appropriate color based on the control's state.
 *
 * This function determines the color to be used for a control based on its
 * current state. The disabled state takes precedence over the hot state.
 *
 * @param[in]   isDisabled  Boolean indicating if the control is in a disabled state.
 *                          If true, the function prioritizes this state when determining
 *                          the returned color.
 * @param[in]   isHot       Boolean indicating if the control is in a hot state.
 *                          This state is considered only if the control is not disabled.
 *
 * @return      COLORREF    The color reference corresponding to the control's state:
 *                          - Disabled: color from `dmlib::getDisabledTextColor()`.
 *                          - Hot: color from `dmlib::getTextColor()`.
 *                          - Default: color from `dmlib::getDarkerTextColor()`.
 */
static COLORREF getColorFromState(bool isDisabled, bool isHot) noexcept
{
	if (isDisabled)
	{
		return dmlib::getDisabledTextColor();
	}
	if (isHot)
	{
		return dmlib::getTextColor();
	}
	return dmlib::getDarkerTextColor();
};

/**
 * @brief Retrieves the appropriate HBRUSH based on the control's state.
 *
 * This function determines the HBRUSH to be used for a control based on its
 * current state. The disabled state takes precedence over the hot state.
 *
 * @param[in]   isDisabled  Boolean indicating if the control is in a disabled state.
 *                          If true, the function prioritizes this state when determining
 *                          the returned HBRUSH.
 * @param[in]   isHot       Boolean indicating if the control is in a hot state.
 *                          This state is considered only if the control is not disabled.
 *
 * @return      HBRUSH      The color reference corresponding to the control's state:
 *                          - Disabled: color from `dmlib::getDlgBackgroundBrush()`.
 *                          - Hot: color from `dmlib::getHotBackgroundBrush()`.
 *                          - Default: color from `dmlib::getCtrlBackgroundBrush()`.
 */
static HBRUSH getBrushFromState(bool isDisabled, bool isHot) noexcept
{
	if (isDisabled)
	{
		return dmlib::getDlgBackgroundBrush();
	}
	if (isHot)
	{
		return dmlib::getHotBackgroundBrush();
	}
	return dmlib::getCtrlBackgroundBrush();
};

/**
 * @brief Retrieves the appropriate HPEN based on the control's state.
 *
 * This function determines the HPEN to be used for a control based on its
 * current state. The disabled state takes precedence over the hot state.
 *
 * @param[in]   isDisabled  Boolean indicating if the control is in a disabled state.
 *                          If true, the function prioritizes this state when determining
 *                          the returned HPEN.
 * @param[in]   isHot       Boolean indicating if the control is in a hot state.
 *                          This state is considered only if the control is not disabled.
 *
 * @return      HPEN        The color reference corresponding to the control's state:
 *                          - Disabled: color from `dmlib::getDisabledEdgePen()`.
 *                          - Hot: color from `dmlib::getHotEdgePen()`.
 *                          - Default: color from `dmlib::getEdgePen()`.
 */
static HPEN getEdgePenFromState(bool isDisabled, bool isHot) noexcept
{
	if (isDisabled)
	{
		return dmlib::getDisabledEdgePen();
	}
	if (isHot)
	{
		return dmlib::getHotEdgePen();
	}
	return dmlib::getEdgePen();
};

/**
 * @brief Get up-down control state.
 *
 * @param[in]   hWnd        Handle to the up-down control.
 * @param[in]   ptCursor    Position of mouse cursor.
 * @param[in]   rcBtn       Rectangle for up-down button.
 *
 * @see UpDownData
 * @see paintUpDown()
 *
 * @note All 4 variants of up-down control buttons have enums with same values
 */
static int getUpDownBtnState(HWND hWnd, const POINT& ptCursor, const RECT& rcBtn) noexcept
{
	if (::IsWindowEnabled(hWnd) == FALSE)
	{
		return  UPS_DISABLED;
	}
	if (::PtInRect(&rcBtn, ptCursor) != FALSE)
	{
		return UPS_HOT;
	}
	return UPS_NORMAL;
}

/**
 * @brief Paints an up-down button with the appropriate background and edge based on its state.
 *
 * This function determines the brush and pen to use for painting an up-down button
 * based on whether it is disabled, hot, or in normal state. The painting includes
 * rounded corners for aesthetics.
 *
 * @param[in]   hdc         Handle to the device context used for painting.
 * @param[in]   rect        Rectangle that defines the area in which to paint the button.
 * @param[in]   isDisabled  Boolean indicating if the button is in a disabled state.
 * @param[in]   isHot       Boolean indicating if the button is in a hot state.
 * @param[in]   roundness   Corner radius of rectangle.
 */
static void paintUpDownBtn(
	HDC hdc,
	const RECT& rect,
	bool isDisabled,
	bool isHot,
	int roundness
) noexcept
{
	HBRUSH hBrush = nullptr;
	HPEN hPen = nullptr;

	if (isDisabled)
	{
		hBrush = dmlib::getDlgBackgroundBrush();
		hPen = dmlib::getDisabledEdgePen();
	}
	else if (isHot)
	{
		hBrush = dmlib::getHotBackgroundBrush();
		hPen = dmlib::getHotEdgePen();
	}
	else
	{
		hBrush = dmlib::getCtrlBackgroundBrush();
		hPen = dmlib::getEdgePen();
	}

	dmlib_paint::paintRoundRect(hdc, rect, hPen, hBrush, roundness, roundness);
}

/**
 * @brief Paints an arrow in a specified direction based on the provided state.
 *
 * This function calculates the appropriate size and position to draw an arrow
 * within the given rectangle based on whether it is in a hot state, its direction,
 * and other parameters.
 *
 * @param[in]   hdc         Handle to the device context used for painting.
 * @param[in]   hWnd        Handle to the control for dpi calculation.
 * @param[in]   upDownData  Reference to layout and state information (segments, orientation, corner radius).
 * @param[in]   rect        Rectangle that defines the area in which to paint the arrow.
 * @param[in]   clr         Color based on state.
 * @param[in]   isPrev      Boolean indicating the direction of the arrow:
 *                          true for "previous" (left/up) and false for "next" (right/down).
 */
static void paintArrow(
	HDC hdc,
	HWND hWnd,
	const dmlib_subclass::UpDownData& upDownData,
	const RECT& rect,
	COLORREF clr,
	bool isPrev
) noexcept
{
	SIZE size{};
	::GetThemePartSize(upDownData.m_themeData.getHTheme(), nullptr, SPNP_UP, UPS_NORMAL, nullptr, TS_TRUE, &size);

	static constexpr std::array<POINTFLOAT, 3> ptsArrowLeft{ { {1.0F, 0.0F}, {0.0F, 0.5F}, {1.0F, 1.0F} } };
	static constexpr std::array<POINTFLOAT, 3> ptsArrowRight{ { {0.0F, 0.0F}, {1.0F, 0.5F}, {0.0F, 1.0F} } };
	static constexpr std::array<POINTFLOAT, 3> ptsArrowUp{ { {0.0F, 1.0F}, {0.5F, 0.0F}, {1.0F, 1.0F} } };
	static constexpr std::array<POINTFLOAT, 3> ptsArrowDown{ { {0.0F, 0.0F}, {0.5F, 1.0F}, {1.0F, 0.0F} } };

	static constexpr auto scaleFactor = 3L;
	static constexpr auto offsetSize = scaleFactor % 2;
	const auto baseSize = static_cast<float>(dmlib_dpi::scale(((size.cy - offsetSize) / scaleFactor) + offsetSize, ::GetParent(hWnd)));

	auto sizeArrow = POINTFLOAT{ baseSize, baseSize };
	auto offsetPosX = 0.0F;
	auto offsetPosY = 0.0F;
	std::array<POINTFLOAT, 3> ptsArrowSelected{};
	if (upDownData.m_isHorizontal)
	{
		if (isPrev)
		{
			ptsArrowSelected = ptsArrowLeft;
			offsetPosX = 1.0F;
		}
		else
		{
			ptsArrowSelected = ptsArrowRight;
			offsetPosX = -1.0F;
		}
		sizeArrow.x *= 0.5F; // ratio adjustment
	}
	else
	{
		if (isPrev)
		{
			ptsArrowSelected = ptsArrowUp;
			offsetPosY = 1.0F;
		}
		else
		{
			ptsArrowSelected = ptsArrowDown;
		}
		sizeArrow.y *= 0.5F;
	}

	const auto xPos = static_cast<float>(rect.left) + ((static_cast<float>(rect.right - rect.left) - sizeArrow.x - offsetPosX) / 2.0F);
	const auto yPos = static_cast<float>(rect.top) + ((static_cast<float>(rect.bottom - rect.top) - sizeArrow.y - offsetPosY) / 2.0F);

	std::array<POINT, 3> ptsArrow{};

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 26446) // Prefer to use gsl::at() instead of unchecked subscript operator (bounds.4).
#pragma warning(disable: 26482) // Only index into arrays using constant expressions.
#endif
	for (size_t i = 0; i < 3; ++i)
	{
		ptsArrow[i].x = static_cast<LONG>((ptsArrowSelected[i].x * sizeArrow.x) + xPos); // NOLINT(cppcoreguidelines-pro-bounds-*)
		ptsArrow[i].y = static_cast<LONG>((ptsArrowSelected[i].y * sizeArrow.y) + yPos); // NOLINT(cppcoreguidelines-pro-bounds-*)
	}
#ifdef _MSC_VER
#pragma warning(pop)
#endif

	const auto hBrush = dmlib_paint::GdiObject{ hdc, ::CreateSolidBrush(clr) };
	const auto hPen = dmlib_paint::GdiObject{ hdc, ::CreatePen(PS_SOLID, 1, clr) };

	::Polygon(hdc, ptsArrow.data(), static_cast<int>(ptsArrow.size()));
}

/**
 * @brief Draws a up-down control.
 *
 * Draws the two-button spinner control using either themed drawing or manual
 * owner-drawn logic depending on OS version and theme availability. Supports both
 * vertical and horizontal orientations and adapts to hover and disabled states.
 *
 * Paint logic:
 * - Background fill with dialog background brush
 * - Rounded corners (optional, based on Windows 11 and parent class)
 * - Direction-aware layout and glyph placement
 *
 * @param[in]       hWnd            Handle to the up-down control.
 * @param[in]       hdc             Device context to draw into.
 * @param[in,out]   upDownData      Reference to layout and state information (segments, orientation, corner radius).
 * @param[in]       iStateIDPrev    State of the up-down previous button.
 * @param[in]       iStateIDNext    State of the up-down next button.
 *
 * @see UpDownData
 * @see paintUpDown()
 * @see paintUpDownBtn()
 * @see paintUpDownBtn()
 */
static void renderUpDown(
	HWND hWnd,
	HDC hdc,
	dmlib_subclass::UpDownData& upDownData,
	int iStateIDPrev,
	int iStateIDNext
) noexcept
{
	::FillRect(hdc, &upDownData.m_rcClient, dmlib::getDlgBackgroundBrush());
	::SetBkMode(hdc, TRANSPARENT);

	auto& themeData = upDownData.m_themeData;
	const bool hasTheme = themeData.ensureTheme(hWnd);
	const auto& hTheme = themeData.getHTheme();

	const bool isHorz = upDownData.m_isHorizontal;

	RECT rcPrev{ upDownData.m_rcPrev };
	RECT rcNext{ upDownData.m_rcNext };

	const bool isDisabled = iStateIDPrev == UPS_DISABLED;
	const bool isHotPrev = iStateIDPrev == UPS_HOT;
	const bool isHotNext = iStateIDNext == UPS_HOT;

	if (hasTheme && dmlib::isAtLeastWindows11() && dmlib_subclass::isThemePrefered())
	{
		int partIdPrev = SPNP_DOWNHORZ;
		int partIdNext = SPNP_UPHORZ;

		if (!isHorz)
		{
			--rcPrev.left;
			--rcNext.left;

			partIdPrev = SPNP_UP;
			partIdNext = SPNP_DOWN;
		}

		::DrawThemeBackground(hTheme, hdc, partIdPrev, iStateIDPrev, &rcPrev, nullptr);
		::DrawThemeBackground(hTheme, hdc, partIdNext, iStateIDNext, &rcNext, nullptr);
		return;
	}

	// Button part

	paintUpDownBtn(hdc, rcPrev, isDisabled, isHotPrev, upDownData.m_cornerRoundness);
	paintUpDownBtn(hdc, rcNext, isDisabled, isHotNext, upDownData.m_cornerRoundness);

	// Glyph part

	const COLORREF clrPrev = getColorFromState(isDisabled, isHotPrev);
	const COLORREF clrNext = getColorFromState(isDisabled, isHotNext);

	if (hasTheme)
	{
		paintArrow(hdc, hWnd, upDownData, rcPrev, clrPrev, true);
		paintArrow(hdc, hWnd, upDownData, rcNext, clrNext, false);
		return;
	}

	const auto hFont = dmlib_paint::GdiObject{ hdc, hWnd };

	static constexpr UINT dtFlags = DT_NOPREFIX | DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP;
	const LONG offset = isHorz ? 1 : 0;

	RECT rcTextPrev{ rcPrev.left, rcPrev.top, rcPrev.right, rcPrev.bottom - offset };
	::SetTextColor(hdc, clrPrev);
	::DrawText(hdc, isHorz ? dmlib_glyph::kArrowLeft : dmlib_glyph::kArrowUp, -1, &rcTextPrev, dtFlags);

	RECT rcTextNext{ rcNext.left + offset, rcNext.top, rcNext.right, rcNext.bottom - offset };
	::SetTextColor(hdc, clrNext);
	::DrawText(hdc, isHorz ? dmlib_glyph::kArrowRight : dmlib_glyph::kArrowDown, -1, &rcTextNext, dtFlags);
}

/**
 * @brief Custom paints an up-down (spinner) control.
 *
 * Draws the up-down control.
 *
 * Paint logic:
 * - Background fill with dialog background brush
 * - Rounded corners (optional, based on Windows 11 and parent class)
 * - Direction-aware layout and glyph placement
 * - Transition effect
 *
 * @param[in]       hWnd        Handle to the up-down control.
 * @param[in]       hdc         Device context to draw into.
 * @param[in,out]   upDownData  Reference to layout and state information (segments, orientation, corner radius).
 *
 * @see UpDownData
 */
static void paintUpDown(
	HWND hWnd,
	HDC hdc,
	dmlib_subclass::UpDownData& upDownData
) noexcept
{
	POINT ptCursor{};
	::GetCursorPos(&ptCursor);
	::ScreenToClient(hWnd, &ptCursor);

	const int iStateIDPrev = getUpDownBtnState(hWnd, ptCursor, upDownData.m_rcPrev);
	const int iStateIDNext = getUpDownBtnState(hWnd, ptCursor, upDownData.m_rcNext);

	if (!dmlib_paint::isAnimationEnabled())
	{
		upDownData.m_wasHotNext = (iStateIDPrev != UPS_HOT) && (::PtInRect(&upDownData.m_rcClient, ptCursor) == TRUE);
		renderUpDown(hWnd, hdc, upDownData, iStateIDPrev, iStateIDNext);
		return;
	}
	
	if (::BufferedPaintRenderAnimation(hWnd, hdc) == TRUE)
	{
		return;
	}

	upDownData.m_themeData.ensureTheme(hWnd);
	const auto& hTheme = upDownData.m_themeData.getHTheme();

	// Animation part - transition

	BP_ANIMATIONPARAMS animParams{};
	animParams.cbSize = sizeof(BP_ANIMATIONPARAMS);
	animParams.style = BPAS_LINEAR;
	int oldStatePrev = upDownData.m_iStateIDPrev;
	int oldStateNext = upDownData.m_iStateIDNext;
	if (iStateIDPrev != upDownData.m_iStateIDPrev && upDownData.m_iStateIDPrev != UPS_NORMAL)
	{
		::GetThemeTransitionDuration(hTheme, SPNP_UP, upDownData.m_iStateIDPrev, iStateIDPrev, TMT_TRANSITIONDURATIONS, &animParams.dwDuration);
		if (iStateIDPrev == UPS_NORMAL)
		{
			oldStateNext = iStateIDNext;
		}
	}

	if (iStateIDNext != upDownData.m_iStateIDNext && upDownData.m_iStateIDNext != UPS_NORMAL)
	{
		::GetThemeTransitionDuration(hTheme, SPNP_UP, upDownData.m_iStateIDNext, iStateIDNext, TMT_TRANSITIONDURATIONS, &animParams.dwDuration);
		if (iStateIDNext == UPS_NORMAL)
		{
			oldStatePrev = iStateIDPrev;
		}
	}

	animParams.dwDuration /= 2;

	RECT rcTmp{ upDownData.m_rcClient };
	if (!upDownData.m_isHorizontal)
	{
		rcTmp.left += dmlib_subclass::UpDownData::kOffset;
	}

	HDC hdcFrom = nullptr;
	HDC hdcTo = nullptr;
	if (HANIMATIONBUFFER hbpAnimation = ::BeginBufferedAnimation(hWnd, hdc, &rcTmp, BPBF_COMPATIBLEBITMAP, nullptr, &animParams, &hdcFrom, &hdcTo);
		hbpAnimation != nullptr)
	{
		if (hdcFrom != nullptr)
		{
			renderUpDown(hWnd, hdcFrom, upDownData, oldStatePrev, oldStateNext);
		}

		if (hdcTo != nullptr)
		{
			renderUpDown(hWnd, hdcTo, upDownData, iStateIDPrev, iStateIDNext);
		}

		upDownData.m_iStateIDPrev = iStateIDPrev;
		upDownData.m_iStateIDNext = iStateIDNext;
		::EndBufferedAnimation(hbpAnimation, TRUE);
	}
	else
	{
		renderUpDown(hWnd, hdc, upDownData, iStateIDPrev, iStateIDNext);
		upDownData.m_iStateIDPrev = iStateIDPrev;
		upDownData.m_iStateIDNext = iStateIDNext;
	}
}

/**
 * @brief Handles `WM_PAINT` message for an up-down (spinner) control.
 *
 * Paints directly if animations are enabled, otherwise uses a memory buffer.
 *
 * @param[in]       hWnd        Handle to the up-down control.
 * @param[in,out]   upDownData  Reference to layout and state information.
 *
 * @see paintUpDown()
 * @see dmlib_subclass::UpDownSubclass()
 */
static void onPaintUpDown(HWND hWnd, dmlib_subclass::UpDownData& upDownData) noexcept
{
	const auto& hMemDC = upDownData.m_bufferData.getHMemDC();

	PAINTSTRUCT ps{};
	HDC hdc = ::BeginPaint(hWnd, &ps);

	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);
	upDownData.updateRect(rcClient);

	if (dmlib_paint::isAnimationEnabled())
	{
		paintUpDown(hWnd, hdc, upDownData);
		::EndPaint(hWnd, &ps);
		return;
	}

	if (!dmlib_paint::isRectValid(ps.rcPaint))
	{
		::EndPaint(hWnd, &ps);
		return;
	}

	if (!upDownData.m_isHorizontal)
	{
		::OffsetRect(&ps.rcPaint, dmlib_subclass::UpDownData::kOffset, 0);
		::OffsetRect(&rcClient, dmlib_subclass::UpDownData::kOffset, 0);
	}

	dmlib_paint::PaintWithBuffer<dmlib_subclass::UpDownData>(upDownData, hdc, ps,
		[&]() noexcept { paintUpDown(hWnd, hMemDC, upDownData); },
		rcClient);

	::EndPaint(hWnd, &ps);
}

/**
 * @brief Window subclass procedure for owner drawn up-down (spinner) control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   UpDownData instance.
 * @return LRESULT Result of message processing.
 *
 * @see paintUpDown()
 * @see dmlib::setUpDownCtrlSubclass()
 * @see dmlib::removeUpDownCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::UpDownSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) noexcept
{
	auto* pUpDownData = reinterpret_cast<UpDownData*>(dwRefData);
	auto& themeData = pUpDownData->m_themeData;
	const auto& hMemDC = pUpDownData->m_bufferData.getHMemDC();

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, UpDownSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<UpDownData>(pUpDownData);
			u_ptrData.reset();
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled() || !themeData.ensureTheme(hWnd))
			{
				break;
			}

			// Do not erase to avoid flickering, background is painted in `WM_PAINT`
			if (!dmlib_paint::isAnimationEnabled()
				&& reinterpret_cast<HDC>(wParam) != hMemDC)
			{
				return FALSE;
			}
			return TRUE;
		}

		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			onPaintUpDown(hWnd, *pUpDownData);
			return 0;
		}

		case WM_DPICHANGED_AFTERPARENT:
		{
			pUpDownData->updateRect(hWnd);
			// Theme is opened again on next use
			themeData.closeTheme();
			return 0;
		}

		case WM_THEMECHANGED:
		{
			themeData.closeTheme();
			break;
		}

		case WM_SIZE:
		case WM_DESTROY:
		{
			if (dmlib_paint::isAnimationEnabled())
			{
				::BufferedPaintStopAllAnimations(hWnd);
			}
			break;
		}

		case WM_MOUSEMOVE:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			// Cursor was over the next button on last paint, now it can be over the previous one
			if (pUpDownData->m_wasHotNext)
			{
				pUpDownData->m_wasHotNext = false;
				::RedrawWindow(hWnd, nullptr, nullptr, RDW_INVALIDATE);
			}

			break;
		}

		case WM_MOUSELEAVE:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			pUpDownData->m_wasHotNext = false;
			::RedrawWindow(hWnd, nullptr, nullptr, RDW_INVALIDATE);

			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Paints a tab item in a tab control.
 *
 * This function handles the rendering of a tab item, determining its appearance
 * based on whether it is selected, hot (hovered), or has an image. It also applies
 * appropriate colors and styles depending on the current visual state of the tab.
 *
 * @param[in]   hdc             Handle to the device context used for painting.
 * @param[in]   hWnd            Handle to the parent tab control window.
 * @param[in]   rcItem          Rectangle defining the area of the tab item.
 * @param[in]   i               Index of the tab item being painted.
 * @param[in]   iSelTab         Index of the currently selected tab.
 * @param[in]   nTabs           Total number of tabs in the tab control.
 * @param[in]   ptCursor        Point representing the current cursor position.
 */
static void paintTabItem(
	HDC hdc,
	HWND hWnd,
	RECT& rcItem,
	int i,
	int iSelTab,
	int nTabs,
	const POINT& ptCursor
) noexcept
{
	RECT rcFrame{ rcItem };

	const bool isHot = ::PtInRect(&rcItem, ptCursor) == TRUE;
	const bool isSelectedTab = (i == iSelTab);
	const LONG paddingTop = dmlib_dpi::scale(2, hWnd);

	::InflateRect(&rcItem, -1, -1);
	rcItem.right += 1;

	auto buffer = std::array<wchar_t, MAX_PATH>{}; // label
	TCITEMW tci{};
	tci.mask = TCIF_TEXT | TCIF_IMAGE | TCIF_STATE;
	tci.dwStateMask = TCIS_HIGHLIGHTED;
	tci.pszText = buffer.data();
	tci.cchTextMax = MAX_PATH - 1;

	TabCtrl_GetItem(hWnd, i, &tci);

	RECT rcText{ rcItem };
	const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
	if ((nStyle & TCS_BUTTONS) == TCS_BUTTONS) // is button
	{
		if (const bool isHighlighted = (tci.dwState & TCIS_HIGHLIGHTED) == TCIS_HIGHLIGHTED;
			isHighlighted)
		{
			::FillRect(hdc, &rcItem, dmlib::getHotBackgroundBrush());
			::SetTextColor(hdc, dmlib::getLinkTextColor());
		}
		else
		{
			::FillRect(hdc, &rcItem, dmlib::getDlgBackgroundBrush());
			::SetTextColor(hdc, dmlib::getDarkerTextColor());
		}
		
		::FrameRect(hdc, &rcFrame, dmlib::getEdgeBrush());
	}
	else
	{
		::OffsetRect(&rcText, 0, 1);

		::SetTextColor(hdc, (isHot || isSelectedTab) ? dmlib::getTextColor() : dmlib::getDarkerTextColor());

		if (isSelectedTab)
		{
			::OffsetRect(&rcText, 0, -1);
			rcFrame.bottom += 1;
			rcFrame.left -= 2;
		}
		else if ((i - 1) == iSelTab)
		{
			rcFrame.top += paddingTop;
		}
		else
		{
			rcFrame.top += paddingTop;
			rcFrame.left -= 1;
		}

		const bool isMultiLine = ((nStyle & TCS_MULTILINE) == TCS_MULTILINE);
		if (const bool isOneLine = isMultiLine ? TabCtrl_GetRowCount(hWnd) == 1 : true;
			isOneLine && i != nTabs - 1)
		{
			rcFrame.right += 1;
		}
	}

	dmlib_paint::paintRect(hdc, rcFrame, dmlib::getEdgePen(), getBrushFromState(isSelectedTab, isHot));

	// Draw image
	if (tci.iImage != -1)
	{
		int cx = 0;
		int cy = 0;
		auto hImagelist = TabCtrl_GetImageList(hWnd);
		static constexpr int offset = 2;
		::ImageList_GetIconSize(hImagelist, &cx, &cy);
		::ImageList_Draw(hImagelist, tci.iImage, hdc, rcText.left + offset, rcText.top + (((rcText.bottom - rcText.top) - cy) / 2), ILD_NORMAL);
		rcText.left += cx;
	}

	if (dmlib::getHighlightColor() != dmlib::getCtrlBackgroundColor()
		&& dmlib::isAtLeastWindows11()
		&& isSelectedTab)
	{
		const RECT rcHighlightLine{ rcFrame.left + 1, rcFrame.top + 1, rcFrame.right - 1, rcFrame.top + paddingTop + 1 };
		dmlib_paint::paintRect(hdc, rcHighlightLine, dmlib::getHighlightPen(), dmlib::getHighlightBrush());
	}

	::DrawText(hdc, tci.pszText, -1, &rcText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

	// Draw focus keyboard cue
	if (!isSelectedTab || ::GetFocus() != hWnd)
	{
		return;
	}

	if (const auto uiState = static_cast<DWORD>(::SendMessage(hWnd, WM_QUERYUISTATE, 0, 0));
		(uiState & UISF_HIDEFOCUS) != UISF_HIDEFOCUS)
	{
		if (dmlib::isAtLeastWindows11())
		{
			rcFrame.top += (paddingTop + 1);
		}
		::InflateRect(&rcFrame, -2, -1);
		::DrawFocusRect(hdc, &rcFrame);
	}
}

/**
 * @struct TabItemExtra
 * @brief `TCITEM` replacement with room for application-defined data larger than `LPARAM`.
 *
 * With `TCIF_PARAM` the tab control copies as many bytes as were set via `TCM_SETITEMEXTRA`,
 * which overruns `TCITEM` when the size is larger than `sizeof(LPARAM)`.
 *
 * Members:
 * - `m_header` : Common header, same layout as the start of `TCITEM`.
 * - `m_extra`  : Application-defined data, placed at the same offset as `TCITEM::lParam`.
 *
 * @note There is no message to query the size, so data larger than `kMaxSize` is not supported.
 */
struct TabItemExtra
{
	static constexpr size_t kMaxSize = 4096;

	TCITEMHEADERW m_header{};
	alignas(LPARAM) std::array<BYTE, kMaxSize> m_extra{};
};

static_assert(offsetof(TabItemExtra, m_extra) == offsetof(TCITEMW, lParam));

/**
 * @brief Retrieves application-defined data of a tab item.
 *
 * @param[in]   hWnd    Handle to the tab control.
 * @param[in]   i       Index of the tab item.
 * @param[out]  item    Buffer receiving the data.
 * @param[in]   fill    Value of bytes not written by the tab control.
 */
static void getTabItemExtra(HWND hWnd, int i, TabItemExtra& item, BYTE fill) noexcept
{
	item.m_header.mask = TCIF_PARAM;
	item.m_extra.fill(fill);
	::SendMessage(hWnd, TCM_GETITEM, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&item));
}

/**
 * @brief Checks if the tab control stores more application-defined data than fits in `LPARAM`.
 *
 * Retrieves the same item with two different fill values. A byte written by the tab control
 * differs from at least one of them.
 *
 * @param[in]       hWnd    Handle to the tab control.
 * @param[in,out]   item    Buffer used to retrieve the data.
 * @return `true` if data set via `TCM_SETITEMEXTRA` is larger than `sizeof(LPARAM)`.
 *
 * @note Size is shared by all items and cannot be changed while the tab control has items.
 */
static bool hasLargeTabItemExtra(HWND hWnd, TabItemExtra& item) noexcept
{
	for (const auto fill : { BYTE{ 0x00 }, BYTE{ 0xFF } })
	{
		getTabItemExtra(hWnd, 0, item, fill);
		if (std::any_of(item.m_extra.cbegin() + sizeof(LPARAM), item.m_extra.cend(),
			[fill](BYTE b) noexcept { return b != fill; }))
		{
			return true;
		}
	}
	return false;
}

/**
 * @brief Retrieves value for `DRAWITEMSTRUCT::itemData` in the same way as the native tab control.
 *
 * @param[in]   hWnd            Handle to the tab control.
 * @param[in]   i               Index of the tab item.
 * @param[out]  item            Buffer receiving the data, must outlive use of the returned value.
 * @param[in]   hasLargeExtra   Result of @ref hasLargeTabItemExtra.
 * @return Pointer to the data if it is larger than `LPARAM`, otherwise the data itself.
 */
static ULONG_PTR getTabItemData(HWND hWnd, int i, TabItemExtra& item, bool hasLargeExtra) noexcept
{
	getTabItemExtra(hWnd, i, item, 0);
	if (hasLargeExtra)
	{
		return reinterpret_cast<ULONG_PTR>(item.m_extra.data());
	}

	ULONG_PTR itemData = 0;
	std::memcpy(&itemData, item.m_extra.data(), sizeof(itemData));
	return itemData;
}

/**
 * @brief Gets the item state for a tab of an owner drawn tab control.
 *
 * @param[in]   isSelected  Whether the tab is selected.
 * @param[in]   isFocused   Whether the tab has focus.
 * @param[in]   hideFocus   Whether focus cue is hidden, used only if the tab has focus.
 * @param[in]   isDisabled  Whether the tab control is disabled.
 * @return UINT Combination of `ODS_*` flags.
 *
 * @see paintTab()
 */
[[nodiscard]] static UINT getTabItemState(bool isSelected, bool isFocused, bool hideFocus, bool isDisabled) noexcept
{
	UINT itemState = 0;

	if (isSelected)
	{
		itemState |= ODS_SELECTED;
	}

	if (isFocused)
	{
		itemState |= ODS_FOCUS;
		if (hideFocus)
		{
			itemState |= ODS_NOFOCUSRECT;
		}
	}

	if (isDisabled)
	{
		itemState |= ODS_DISABLED;
	}

	return itemState;
}

/**
 * @brief Custom paints tab items.
 *
 * Iterates through all tabs in a `SysTabControl32`, applying customized backgrounds,
 * text colors, focus indicators, and optional icon drawing. Handles both button-style
 * (`TCS_BUTTONS`) and standard tab layouts, adapting based on hover state, selection,
 * and focus cue.
 *
 * Paint logic includes:
 * - Retrieves label and optional image via `TCITEM` and `ImageList_Draw`
 * - Applies coloring based on selection, hover, and tab style
 * - Clips each tab to avoid flickering during overlapping redraw
 * - Draws optional focus rectangle if control has input focus via keyboard
 *
 * @note Currently only works for horizontal style.
 *
 * @param[in]   hWnd    Handle to the tab control.
 * @param[in]   hdc     Device context to draw into.
 * @param[in]   rect    Tab control rectangle.
 */
static void paintTab(HWND hWnd, HDC hdc, const RECT& rect) noexcept
{
	::FillRect(hdc, &rect, dmlib::getDlgBackgroundBrush());

	const auto iSelTab = TabCtrl_GetCurSel(hWnd);
	const auto nTabs = TabCtrl_GetItemCount(hWnd);

	// Content frame starts under the selected tab, with button style under the last one
	int iTab = iSelTab;

	const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);

	if ((nStyle & TCS_BUTTONS) == TCS_BUTTONS)
	{
		iTab = nTabs - 1;
	}

	RECT rcSelTab{};
	TabCtrl_GetItemRect(hWnd, iTab, &rcSelTab);

	// Keep the current clip region to restore it later, `nullptr` if there is none
	auto holdClip = ::CreateRectRgn(0, 0, 0, 0);
	if (::GetClipRgn(hdc, holdClip) != 1)
	{
		::DeleteObject(holdClip);
		holdClip = nullptr;
	}

	// Do not paint the content frame over the tab
	::ExcludeClipRect(hdc, rcSelTab.left, rcSelTab.top, rcSelTab.right, rcSelTab.bottom);
	rcSelTab.bottom -= 1;

	static const int roundness = dmlib::isAtLeastWindows11() ? dmlib_paint::kWin11CornerRoundness : 0;
	const RECT rcCont{ rect.left, rcSelTab.bottom, rect.right, rect.bottom };
	dmlib_paint::paintRoundFrameRect(hdc, rcCont, dmlib::getEdgePen(), roundness, roundness);

	::SelectClipRgn(hdc, holdClip);

	const auto hPen = dmlib_paint::GdiObject{ hdc, dmlib::getEdgePen(), true };
	const auto hFont = dmlib_paint::GdiObject{ hdc, hWnd };

	POINT ptCursor{};
	::GetCursorPos(&ptCursor);
	::ScreenToClient(hWnd, &ptCursor);

	::SetBkMode(hdc, TRANSPARENT);

	const bool isOwnerDraw = (nStyle & TCS_OWNERDRAWFIXED) != 0;
	const auto ctlId = isOwnerDraw ? static_cast<UINT>(::GetDlgCtrlID(hWnd)) : 0U;
	const HWND hParent = isOwnerDraw ? ::GetParent(hWnd) : nullptr;
	const bool isDisabled = (nStyle & WS_DISABLED) != 0;
	const bool hasFocus = isOwnerDraw && (::GetFocus() == hWnd);
	const int iFocusTab = hasFocus ? TabCtrl_GetCurFocus(hWnd) : -1;
	const bool hideFocus = hasFocus
		&& ((static_cast<DWORD>(::SendMessage(hWnd, WM_QUERYUISTATE, 0, 0)) & UISF_HIDEFOCUS) == UISF_HIDEFOCUS);
	TabItemExtra itemExtra{};
	const bool hasLargeExtra = isOwnerDraw && nTabs > 0 && hasLargeTabItemExtra(hWnd, itemExtra);

	for (int i = 0; i < nTabs; ++i)
	{
		RECT rcItem{};
		TabCtrl_GetItemRect(hWnd, i, &rcItem);

		if (RECT rcIntersect{};
			::IntersectRect(&rcIntersect, &rect, &rcItem) == FALSE)
		{
			continue; // Skip to the next iteration when there is no intersection
		}

		if (isOwnerDraw) // parent draws the tab
		{
			const bool isSelected = (iSelTab == i);
			const bool isFocused = hasFocus && (iFocusTab == i);

			const DRAWITEMSTRUCT dis{
				ODT_TAB
				, ctlId
				, static_cast<UINT>(i)
				, ODA_DRAWENTIRE
				, getTabItemState(isSelected, isFocused, hideFocus, isDisabled)
				, hWnd
				, hdc
				, rcItem
				, getTabItemData(hWnd, i, itemExtra, hasLargeExtra)
			};

			::SetTextColor(hdc, getColorFromState(isDisabled, isSelected));
			::SendMessage(hParent, WM_DRAWITEM, ctlId, reinterpret_cast<LPARAM>(&dis));
			continue;
		}

		const RECT rcTmp{ rcItem.left - 2, rcItem.top, rcItem.right + 1, rcItem.bottom };
		HRGN hClip = ::CreateRectRgnIndirect(&rcTmp);
		::SelectClipRgn(hdc, hClip);

		paintTabItem(hdc, hWnd, rcItem, i, iSelTab, nTabs, ptCursor);

		::SelectClipRgn(hdc, holdClip);
		::DeleteObject(hClip);
	}

	::SelectClipRgn(hdc, holdClip);
	if (holdClip != nullptr)
	{
		::DeleteObject(holdClip);
		holdClip = nullptr;
	}
}

/**
 * @brief Window subclass procedure for owner drawn tab control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   TabData instance.
 * @return LRESULT Result of message processing.
 *
 * @see paintTab()
 * @see dmlib::setTabCtrlPaintSubclass()
 * @see dmlib::removeTabCtrlPaintSubclass()
 */
LRESULT CALLBACK dmlib_subclass::TabPaintSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) noexcept
{
	auto* pTabData = reinterpret_cast<TabData*>(dwRefData);
	const auto& hMemDC = pTabData->m_bufferData.getHMemDC();

	if (const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
		((nStyle & TCS_VERTICAL) != 0)
		&& (uMsg != WM_NCDESTROY))
	{
		return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
	}

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, TabPaintSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<TabData>(pTabData);
			u_ptrData.reset();
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			if (reinterpret_cast<HDC>(wParam) != hMemDC)
			{
				return FALSE;
			}
			return TRUE;
		}

		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			PAINTSTRUCT ps{};
			HDC hdc = ::BeginPaint(hWnd, &ps);

			if (!dmlib_paint::isRectValid(ps.rcPaint))
			{
				::EndPaint(hWnd, &ps);
				return 0;
			}

			RECT rcClient{};
			::GetClientRect(hWnd, &rcClient);
			dmlib_paint::PaintWithBuffer<TabData>(*pTabData, hdc, ps,
				[&]() noexcept { paintTab(hWnd, hMemDC, rcClient); },
				hWnd);

			::EndPaint(hWnd, &ps);
			return 0;
		}

		case WM_ENABLE:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			::RedrawWindow(hWnd, nullptr, nullptr, RDW_INVALIDATE);
			break;
		}

		case WM_UPDATEUISTATE:
		{
			if ((HIWORD(wParam) & (UISF_HIDEACCEL | UISF_HIDEFOCUS)) != 0)
			{
				::InvalidateRect(hWnd, nullptr, FALSE);
			}
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Window subclass procedure for tab control's up-down control subclassing.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   Reserved data (unused).
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setUpDownCtrlSubclass()
 * @see dmlib::setTabCtrlUpDownSubclass()
 * @see dmlib::removeTabCtrlUpDownSubclass()
 */
LRESULT CALLBACK dmlib_subclass::TabUpDownSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	[[maybe_unused]] DWORD_PTR dwRefData
) noexcept
{
	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, TabUpDownSubclass, uIdSubclass);
			break;
		}

		case WM_PARENTNOTIFY:
		{
			if (LOWORD(wParam) == WM_CREATE)
			{
				auto hUpDown = reinterpret_cast<HWND>(lParam);
				if (dmlib_subclass::WndClassName::cmpWndClassName(hUpDown, UPDOWN_CLASS))
				{
					dmlib::setUpDownCtrlSubclass(hUpDown);
					return 0;
				}
			}
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Paints a custom non-client border for list box and edit controls.
 *
 * Paints an inner and outer border using custom colors.
 * The outer border highlights when the window is hot (hovered) or focused.
 *
 * @param[in]   hWnd                Handle to the target list box or edit control.
 * @param[in]   borderMetricsData   Precomputed system metrics and hot state.
 */
static void ncPaintCustomBorder(HWND hWnd, const dmlib_subclass::BorderMetricsData& borderMetricsData) noexcept
{
	HDC hdc = ::GetWindowDC(hWnd);
	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);
	rcClient.right += (2 * borderMetricsData.m_xEdge);

	const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
	if ((nStyle & WS_VSCROLL) == WS_VSCROLL)
	{
		rcClient.right += borderMetricsData.m_xScroll;
	}

	rcClient.bottom += (2 * borderMetricsData.m_yEdge);

	if ((nStyle & WS_HSCROLL) == WS_HSCROLL)
	{
		rcClient.bottom += borderMetricsData.m_yScroll;
	}

	const HPEN hPen = ::CreatePen(PS_SOLID, 1, (::IsWindowEnabled(hWnd) == TRUE) ? dmlib::getBackgroundColor() : dmlib::getDlgBackgroundColor());
	RECT rcInner{ rcClient };
	::InflateRect(&rcInner, -1, -1);
	dmlib_paint::paintFrameRect(hdc, rcInner, hPen);
	::DeleteObject(hPen);

	POINT ptCursor{};
	::GetCursorPos(&ptCursor);
	::ScreenToClient(hWnd, &ptCursor);

	const bool isHot = ::PtInRect(&rcClient, ptCursor) == TRUE;
	const bool hasFocus = ::GetFocus() == hWnd;
	const bool isEditReadOnly = borderMetricsData.m_isEdit && (nStyle & ES_READONLY) == ES_READONLY;

	const HPEN hEnabledPen = (!isEditReadOnly && ((borderMetricsData.m_isHot && isHot) || hasFocus)) ? dmlib::getHotEdgePen() : dmlib::getEdgePen();

	static const int roundness = dmlib::isAtLeastWindows11() ? dmlib_paint::kWin11CornerRoundness : 0;
	dmlib_paint::paintRoundRect(
		hdc,
		rcClient,
		(::IsWindowEnabled(hWnd) == TRUE) ? hEnabledPen : dmlib::getDisabledEdgePen(),
		static_cast<HBRUSH>(::GetStockObject(NULL_BRUSH)),
		roundness,
		roundness
	);

	if (dmlib::getHighlightColor() != dmlib::getCtrlBackgroundColor()
		&& dmlib::isAtLeastWindows11()
		&& hasFocus
		&& borderMetricsData.m_isEdit)
	{
		const RECT rcHighlightBottomLine{ rcClient.left, rcClient.bottom - dmlib_dpi::scale(2, hWnd), rcClient.right, rcClient.bottom};
		dmlib_paint::paintRoundRect(hdc, rcHighlightBottomLine, dmlib::getHighlightPen(), dmlib::getHighlightBrush(), roundness, roundness);
	}

	::ReleaseDC(hWnd, hdc);
}

/**
 * @brief Window subclass procedure for owner drawn border for list box and edit controls.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   BorderMetricsData instance.
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setCustomBorderForListBoxOrEditCtrlSubclass()
 * @see dmlib::removeCustomBorderForListBoxOrEditCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::CustomBorderSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) noexcept
{
	auto* pBorderMetricsData = reinterpret_cast<BorderMetricsData*>(dwRefData);

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, CustomBorderSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<BorderMetricsData>(pBorderMetricsData);
			u_ptrData.reset();
			break;
		}

		case WM_NCPAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			// Default painting is needed for scroll bars
			::DefSubclassProc(hWnd, uMsg, wParam, lParam);

			ncPaintCustomBorder(hWnd, *pBorderMetricsData);

			return 0;
		}

		case WM_NCCALCSIZE:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			// Make room for the custom border
			auto* lpRect = reinterpret_cast<LPRECT>(lParam);
			::InflateRect(lpRect, -(pBorderMetricsData->m_xEdge), -(pBorderMetricsData->m_yEdge));

			break;
		}

		case WM_DPICHANGED_AFTERPARENT:
		{
			pBorderMetricsData->setMetricsForDpi(dmlib_dpi::GetDpiForParent(hWnd));
			dmlib::redrawWindowFrame(hWnd);
			return 0;
		}

		case WM_MOUSEMOVE:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			// Hot state does not change the border of a focused control
			if (::GetFocus() == hWnd)
			{
				break;
			}

			TRACKMOUSEEVENT tme{};
			tme.cbSize = sizeof(TRACKMOUSEEVENT);
			tme.dwFlags = TME_LEAVE; // to get `WM_MOUSELEAVE`
			tme.hwndTrack = hWnd;
			tme.dwHoverTime = HOVER_DEFAULT;
			::TrackMouseEvent(&tme);

			if (!pBorderMetricsData->m_isHot)
			{
				pBorderMetricsData->m_isHot = true;
				dmlib::redrawWindowFrame(hWnd);
			}
			break;
		}

		case WM_MOUSELEAVE:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			if (pBorderMetricsData->m_isHot)
			{
				pBorderMetricsData->m_isHot = false;
				dmlib::redrawWindowFrame(hWnd);
			}

			TRACKMOUSEEVENT tme{};
			tme.cbSize = sizeof(TRACKMOUSEEVENT);
			tme.dwFlags = TME_LEAVE | TME_CANCEL;
			tme.hwndTrack = hWnd;
			tme.dwHoverTime = HOVER_DEFAULT;
			::TrackMouseEvent(&tme);
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Get combo box state and client rectangle.
 *
 * @param[in]       hWnd        Handle to the combo box control.
 * @param[in,out]   rcClient    Rectangle for combo box.
 *
 * @see ComboBoxData
 * @see paintComboBox()
 */
static int getComboBoxStateAndRect(HWND hWnd, RECT& rcClient) noexcept
{
	::GetClientRect(hWnd, &rcClient);

	POINT ptCursor{};
	::GetCursorPos(&ptCursor);
	::ScreenToClient(hWnd, &ptCursor);

	if (::IsWindowEnabled(hWnd) == FALSE)
	{
		return  CBXSR_DISABLED;
	}
	if (::PtInRect(&rcClient, ptCursor) != FALSE)
	{
		return CBXSR_HOT;
	}
	return CBXSR_NORMAL;
}

/**
 * @brief Draws a combo box control with `CBS_SIMPLE` or `CBS_DROPDOWN` style.
 *
 * This function handles owner-drawn drawing of a combo box, adapting its
 * appearance based on:
 * - Control style (`CBS_SIMPLE`, `CBS_DROPDOWN`)
 * - Enabled/disabled state
 * - Hot (hover) state
 * - Focus state
 * - Dark mode theme availability
 *
 * Paint logic:
 * - Draws background with different brushes for normal, hot, and disabled states
 * - Uses `COMBOBOXINFO` to retrieve subcomponent rectangles.
 * - Draws text using theme APIs if available, otherwise GDI
 * - For `CBS_SIMPLE` and `CBS_DROPDOWN`, text is handled by the child edit control.
 * - The drop-down arrow is drawn either via `DrawThemeBackground` or a manual glyph.
 * - Borders are drawn with pens with custom colors depending on state (rounded corners on Windows 11+).
 * - Uses `ExcludeClipRect` to avoid overpainting the text/edit area.
 *
 * @param[in]       hWnd            Handle to the combo box control.
 * @param[in]       hdc             Device context to draw into.
 * @param[in,out]   comboBoxData    Reference to the combo box' theme and style data.
 * @param[in]       iStateId        State of the combo box.
 *
 * @see ComboBoxData
 * @see paintComboBox()
 * @see renderComboBoxList()
 */
static void renderComboBoxEdit(
	HWND hWnd,
	HDC hdc,
	dmlib_subclass::ComboBoxData& comboBoxData,
	int iStateId
) noexcept
{
	auto& themeData = comboBoxData.m_themeData;
	const auto& hTheme = themeData.getHTheme();
	const bool hasTheme = themeData.ensureTheme(hWnd);

	const bool isSimple = comboBoxData.m_cbStyle == CBS_SIMPLE;

	COMBOBOXINFO cbi{};
	cbi.cbSize = sizeof(COMBOBOXINFO);
	::GetComboBoxInfo(hWnd, &cbi);

	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);
	::DrawThemeParentBackground(hWnd, hdc, &rcClient); // to avoid unpainted corners in some cases on Windows 11

	const bool isDisabled = iStateId == CBXSR_DISABLED;
	const bool isHot = iStateId == CBXSR_HOT;

	bool hasFocus = false;

	RECT rcArrow{ cbi.rcButton };
	rcArrow.left -= 1;

	// Text part

	if (comboBoxData.m_cbStyle == CBS_DROPDOWN && cbi.hwndItem != nullptr)
	{
		hasFocus = ::GetFocus() == cbi.hwndItem;
		const HBRUSH hBrush = getBrushFromState(isDisabled, isHot);
		::FillRect(hdc, &rcArrow, hBrush);
	}

	const HPEN hPen = getEdgePenFromState(isDisabled, isHot || hasFocus || isSimple);
	const auto holdPen = dmlib_paint::GdiObject{ hdc, hPen, true};

	// Drop down arrow part
	if (comboBoxData.m_cbStyle == CBS_DROPDOWN)
	{
		if (hasTheme
			&& (dmlib::isExperimentalSupported()
				|| !dmlib::isDarkDmTypeUsed()))
		{
			const RECT rcThemedArrow{ rcArrow.left, rcArrow.top - 1, rcArrow.right, rcArrow.bottom - 1 };
			::DrawThemeBackground(hTheme, hdc, CP_DROPDOWNBUTTONRIGHT, isDisabled ? CBXSR_DISABLED : CBXSR_NORMAL, &rcThemedArrow, nullptr);
		}
		else
		{
			const auto holdFont = dmlib_paint::GdiObject{ hdc, hWnd };

			::SetTextColor(hdc, getColorFromState(isDisabled, isHot));
			static constexpr UINT dtFlags = DT_NOPREFIX | DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP;
			::SetBkMode(hdc, TRANSPARENT);
			::DrawText(hdc, dmlib_glyph::kArrowDown, -1, &rcArrow, dtFlags);
		}
	}

	// Frame part
	::ExcludeClipRect(hdc, cbi.rcItem.left, cbi.rcItem.top, cbi.rcItem.right, cbi.rcItem.bottom);

	if (isSimple && cbi.hwndList != nullptr)
	{
		RECT rcItem{ cbi.rcItem };
		::MapWindowPoints(cbi.hwndItem, hWnd, reinterpret_cast<LPPOINT>(&rcItem), 2);
		rcClient.bottom = rcItem.bottom;
	}

	RECT rcInner{ rcClient };
	::InflateRect(&rcInner, -1, -1);

	if (comboBoxData.m_cbStyle == CBS_DROPDOWN)
	{
		const std::array<POINT, 2> edge{ {
			{ rcArrow.left - 1, rcArrow.top },
			{ rcArrow.left - 1, rcArrow.bottom }
		} };
		::Polyline(hdc, edge.data(), static_cast<int>(edge.size()));

		::ExcludeClipRect(hdc, rcArrow.left - 1, rcArrow.top, rcArrow.right, rcArrow.bottom);

		rcInner.right = rcArrow.left - 1;
	}

	HPEN hInnerPen = ::CreatePen(PS_SOLID, 1, isDisabled ? dmlib::getDlgBackgroundColor() : dmlib::getBackgroundColor());
	dmlib_paint::paintFrameRect(hdc, rcInner, hInnerPen);
	::DeleteObject(hInnerPen);
	::InflateRect(&rcInner, -1, -1);
	::FillRect(hdc, &rcInner, isDisabled ? dmlib::getDlgBackgroundBrush() : dmlib::getCtrlBackgroundBrush());

	static const int roundness = dmlib::isAtLeastWindows11() ? dmlib_paint::kWin11CornerRoundness : 0;
	dmlib_paint::paintRoundFrameRect(hdc, rcClient, hPen, roundness, roundness);
}

/**
 * @brief Gets the item state for the selection field of an owner drawn combo box.
 *
 * Uses the same flags as the system does for `WM_DRAWITEM`.
 *
 * @param[in]   hWnd        Handle to the combo box control.
 * @param[in]   isDisabled  Whether the combo box is disabled.
 * @param[in]   isActive    Whether the combo box has focus and its list is not dropped down.
 * @return UINT Combination of `ODS_*` flags.
 *
 * @see renderComboBoxList()
 */
[[nodiscard]] static UINT getComboBoxItemState(HWND hWnd, bool isDisabled, bool isActive) noexcept
{
	UINT itemState = ODS_COMBOBOXEDIT;

	if (isDisabled)
	{
		itemState |= ODS_DISABLED;
	}
	else if (isActive)
	{
		itemState |= ODS_SELECTED | ODS_FOCUS;
	}

	const auto uiState = static_cast<DWORD>(::SendMessage(hWnd, WM_QUERYUISTATE, 0, 0));
	if ((uiState & UISF_HIDEACCEL) == UISF_HIDEACCEL)
	{
		itemState |= ODS_NOACCEL;
	}

	if ((uiState & UISF_HIDEFOCUS) == UISF_HIDEFOCUS)
	{
		itemState |= ODS_NOFOCUSRECT;
	}

	return itemState;
}

/**
 * @brief Draws a combo box control with `CBS_DROPDOWNLIST` style.
 *
 * This function handles owner-drawn drawing of a combo box, adapting its
 * appearance based on:
 * - Enabled/disabled state
 * - Hot (hover) state
 * - Focus state
 * - Dark mode theme availability
 * - `CBS_OWNERDRAWFIXED` and `CBS_OWNERDRAWVARIABLE` flags
 *
 * Paint logic:
 * - Draws background with different brushes for normal, hot, and disabled states
 * - Uses `COMBOBOXINFO` to retrieve subcomponent rectangles.
 * - Draws text using theme APIs if available, otherwise GDI
 * - For `CBS_DROPDOWNLIST`, draws the selected item text directly.
 * - The drop-down arrow is drawn either via `DrawThemeBackground` or a manual glyph.
 * - Borders are drawn with pens with custom colors depending on state (rounded corners on Windows 11+).
 * - Uses `ExcludeClipRect` to avoid overpainting the text/edit area.
 *
 * @param[in]       hWnd            Handle to the combo box control.
 * @param[in]       hdc             Device context to draw into.
 * @param[in,out]   comboBoxData    Reference to the combo box' theme and style data.
 * @param[in]       iStateId        State of the combo box.
 *
 * @see ComboBoxData
 * @see paintComboBox()
 * @see renderComboBoxEdit()
 */
static void renderComboBoxList(
	HWND hWnd,
	HDC hdc,
	dmlib_subclass::ComboBoxData& comboBoxData,
	int iStateId
) DMLIB_BUF_NOEXCEPT
{
	auto& themeData = comboBoxData.m_themeData;
	const auto& hTheme = themeData.getHTheme();

	const bool hasTheme = themeData.ensureTheme(hWnd);

	COMBOBOXINFO cbi{};
	cbi.cbSize = sizeof(COMBOBOXINFO);
	::GetComboBoxInfo(hWnd, &cbi);

	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);

	const auto holdFont = dmlib_paint::GdiObject{ hdc, hWnd };

	RECT rcArrow{ cbi.rcButton };
	rcArrow.left -= 1;

	const bool isDisabled = iStateId == CBXSR_DISABLED;
	const bool isHot = iStateId == CBXSR_HOT;

	const HBRUSH hBrush = getBrushFromState(isDisabled, isHot);
	const COLORREF clrText = isDisabled ? dmlib::getDisabledTextColor() : dmlib::getTextColor();

	// Text part

	// erase background on item change
	::FillRect(hdc, &rcClient, hBrush);

	const bool hasFocus = ::GetFocus() == hWnd;
	const bool isActive = !isDisabled && hasFocus && ::SendMessage(hWnd, CB_GETDROPPEDSTATE, 0, 0) == FALSE;
	bool drawFocus = isActive;

	if (const auto index = static_cast<int>(::SendMessage(hWnd, CB_GETCURSEL, 0, 0));
		index != CB_ERR)
	{
		if (const bool isOwnerDraw = (::GetWindowLongPtr(hWnd, GWL_STYLE) & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE)) != 0;
			isOwnerDraw)
		{
			const auto itemData = ::SendMessage(hWnd, CB_GETITEMDATA, static_cast<WPARAM>(index), 0);
			const int id = ::GetDlgCtrlID(hWnd);

			const DRAWITEMSTRUCT dis{
				ODT_COMBOBOX
				, static_cast<UINT>(id)
				, static_cast<UINT>(index)
				, ODA_DRAWENTIRE
				, getComboBoxItemState(hWnd, isDisabled, isActive)
				, hWnd
				, hdc
				, cbi.rcItem
				, static_cast<ULONG_PTR>(itemData)
			};

			::SetTextColor(hdc, clrText);
			::SendMessage(::GetParent(hWnd), WM_DRAWITEM, static_cast<WPARAM>(id), reinterpret_cast<LPARAM>(&dis));
			drawFocus = false; // parent draws focus rectangle based on item state
		}
		else
		{
			const auto bufferLen = static_cast<size_t>(::SendMessage(hWnd, CB_GETLBTEXTLEN, static_cast<WPARAM>(index), 0));
			auto buffer = DMLIB_BUF_WSTRING(bufferLen + 1, L'\0');
			::SendMessage(hWnd, CB_GETLBTEXT, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(buffer.data()));

			RECT rcText{ cbi.rcItem };
			::InflateRect(&rcText, -2, 0);

			static constexpr DWORD dtFlags = DT_NOPREFIX | DT_LEFT | DT_VCENTER | DT_SINGLELINE;
			if (hasTheme)
			{
				DTTOPTS dtto{};
				dtto.dwSize = sizeof(DTTOPTS);
				dtto.dwFlags = DTT_TEXTCOLOR;
				dtto.crText = clrText;

				::DrawThemeTextEx(hTheme, hdc, CP_DROPDOWNITEM, iStateId, buffer.c_str(), -1, dtFlags, &rcText, &dtto);
			}
			else
			{
				::SetTextColor(hdc, clrText);
				::SetBkMode(hdc, TRANSPARENT);
				::DrawText(hdc, buffer.c_str(), -1, &rcText, dtFlags);
			}
		}
	}

	if (drawFocus)
	{
		::DrawFocusRect(hdc, &cbi.rcItem);
	}

	const HPEN hPen = getEdgePenFromState(isDisabled, isHot || hasFocus);
	const auto holdPen = dmlib_paint::GdiObject{ hdc, hPen, true };

	// Drop down arrow part
	if (hasTheme
		&& (dmlib::isExperimentalSupported()
			|| !dmlib::isDarkDmTypeUsed()))
	{
		const RECT rcThemedArrow{ rcArrow.left, rcArrow.top - 1, rcArrow.right, rcArrow.bottom - 1 };
		::DrawThemeBackground(hTheme, hdc, CP_DROPDOWNBUTTONRIGHT, isDisabled ? CBXSR_DISABLED : CBXSR_NORMAL, &rcThemedArrow, nullptr);
	}
	else
	{
		::SetTextColor(hdc, getColorFromState(isDisabled, isHot));
		static constexpr UINT dtFlags = DT_NOPREFIX | DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP;
		::DrawText(hdc, dmlib_glyph::kArrowDown, -1, &rcArrow, dtFlags);
	}

	// Frame part
	::ExcludeClipRect(hdc, rcClient.left + 1, rcClient.top + 1, rcClient.right - 1, rcClient.bottom - 1);

	static const int roundness = dmlib::isAtLeastWindows11() ? dmlib_paint::kWin11CornerRoundness : 0;
	dmlib_paint::paintRoundFrameRect(hdc, rcClient, hPen, roundness, roundness);
}

/**
 * @brief Draws a combo box control.
 *
 * This wrapper draws appropriate combo box based on its style.
 *
 * @param[in]       hWnd            Handle to the combo box control.
 * @param[in]       hdc             Device context to draw into.
 * @param[in,out]   comboBoxData    Reference to the combo box' theme and style data.
 * @param[in]       iStateId        State of the combo box.
 *
 * @see ComboBoxData
 * @see paintComboBox()
 * @see renderComboBoxEdit()
 * @see renderComboBoxList()
 */
static void renderComboBox(
	HWND hWnd,
	HDC hdc,
	dmlib_subclass::ComboBoxData& comboBoxData,
	int iStateId
) DMLIB_BUF_NOEXCEPT
{
	if (comboBoxData.m_cbStyle == CBS_DROPDOWNLIST)
	{
		renderComboBoxList(hWnd, hdc, comboBoxData, iStateId);
	}
	else
	{
		renderComboBoxEdit(hWnd, hdc, comboBoxData, iStateId);
	}
}

/**
 * @brief Custom paints a combo box control.
 *
 * This function handles owner-drawn drawing of a combo box,
 * adapting its appearance based on:
 * - Control style (`CBS_SIMPLE`, `CBS_DROPDOWN`, `CBS_DROPDOWNLIST`)
 * - Transition effect for `CBS_DROPDOWNLIST`
 * - Enabled/disabled state
 * - Hot (hover) state
 *
 * @param[in]       hWnd            Handle to the combo box control.
 * @param[in]       hdc             Device context to draw into.
 * @param[in,out]   comboBoxData    Reference to the combo box' theme and style data.
 *
 * @see ComboBoxData
 * @see renderComboBoxEdit()
 * @see renderComboBoxList()
 */
static void paintComboBox(HWND hWnd, HDC hdc, dmlib_subclass::ComboBoxData& comboBoxData) DMLIB_BUF_NOEXCEPT
{
	RECT rcClient{};
	const int iStateID = getComboBoxStateAndRect(hWnd, rcClient);

	if (comboBoxData.m_cbStyle == CBS_SIMPLE)
	{
		renderComboBoxEdit(hWnd, hdc, comboBoxData, iStateID);
		return;
	}

	if (!dmlib_paint::isAnimationEnabled())
	{
		renderComboBox(hWnd, hdc, comboBoxData, iStateID);
		return;
	}

	if (::BufferedPaintRenderAnimation(hWnd, hdc) == TRUE)
	{
		return;
	}

	comboBoxData.m_themeData.ensureTheme(hWnd);
	const auto& hTheme = comboBoxData.m_themeData.getHTheme();

	// Animation part - transition

	BP_ANIMATIONPARAMS animParams{};
	animParams.cbSize = sizeof(BP_ANIMATIONPARAMS);
	animParams.style = BPAS_LINEAR;
	if (iStateID != comboBoxData.m_iStateID)
	{
		::GetThemeTransitionDuration(hTheme, CP_DROPDOWNBUTTONRIGHT, comboBoxData.m_iStateID, iStateID, TMT_TRANSITIONDURATIONS, &animParams.dwDuration);
	}

	HDC hdcFrom = nullptr;
	HDC hdcTo = nullptr;
	if (HANIMATIONBUFFER hbpAnimation = ::BeginBufferedAnimation(hWnd, hdc, &rcClient, BPBF_COMPATIBLEBITMAP, nullptr, &animParams, &hdcFrom, &hdcTo);
		hbpAnimation != nullptr)
	{
		if (hdcFrom != nullptr)
		{
			renderComboBox(hWnd, hdcFrom, comboBoxData, comboBoxData.m_iStateID);
		}

		if (hdcTo != nullptr)
		{
			renderComboBox(hWnd, hdcTo, comboBoxData, iStateID);
		}

		comboBoxData.m_iStateID = iStateID;
		::EndBufferedAnimation(hbpAnimation, TRUE);
	}
	else
	{
		renderComboBox(hWnd, hdc, comboBoxData, iStateID);
		comboBoxData.m_iStateID = iStateID;
	}
}

/**
 * @brief Handles `WM_PAINT` message for a combo box control.
 *
 * Uses a memory buffer for `CBS_DROPDOWNLIST` style if animations are not enabled,
 * otherwise paints directly.
 *
 * @param[in]       hWnd            Handle to the combo box control.
 * @param[in,out]   comboBoxData    Reference to the combo box' theme, state, and style data.
 *
 * @see paintComboBox()
 * @see dmlib_subclass::ComboBoxSubclass()
 */
static void onPaintComboBox(HWND hWnd, dmlib_subclass::ComboBoxData& comboBoxData) DMLIB_BUF_NOEXCEPT
{
	const auto& hMemDC = comboBoxData.m_bufferData.getHMemDC();

	PAINTSTRUCT ps{};
	HDC hdc = ::BeginPaint(hWnd, &ps);

	if (!dmlib_paint::isAnimationEnabled()
		&& comboBoxData.m_cbStyle == CBS_DROPDOWNLIST)
	{
		if (!dmlib_paint::isRectValid(ps.rcPaint))
		{
			::EndPaint(hWnd, &ps);
			return;
		}

		dmlib_paint::PaintWithBuffer<dmlib_subclass::ComboBoxData>(comboBoxData, hdc, ps,
			[&]() DMLIB_BUF_NOEXCEPT { paintComboBox(hWnd, hMemDC, comboBoxData); },
			hWnd);
	}
	else
	{
		paintComboBox(hWnd, hdc, comboBoxData);
	}

	::EndPaint(hWnd, &ps);
}

/**
 * @brief Window subclass procedure for owner drawn combo box control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   ComboBoxData instance.
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setComboBoxCtrlSubclass()
 * @see dmlib::removeComboBoxCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::ComboBoxSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) DMLIB_BUF_NOEXCEPT
{
	auto* pComboboxData = reinterpret_cast<ComboBoxData*>(dwRefData);
	auto& themeData = pComboboxData->m_themeData;
	const auto& hMemDC = pComboboxData->m_bufferData.getHMemDC();

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, ComboBoxSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<ComboBoxData>(pComboboxData);
			u_ptrData.reset();
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled() || !themeData.ensureTheme(hWnd))
			{
				break;
			}

			if (!dmlib_paint::isAnimationEnabled()
				&& pComboboxData->m_cbStyle == CBS_DROPDOWNLIST
				&& reinterpret_cast<HDC>(wParam) != hMemDC)
			{
				return FALSE;
			}
			return TRUE;
		}

		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			onPaintComboBox(hWnd, *pComboboxData);
			return 0;
		}

		case WM_DPICHANGED_AFTERPARENT:
		{
			themeData.closeTheme();
			return 0;
		}

		case WM_THEMECHANGED:
		{
			themeData.closeTheme();
			break;
		}

		case WM_SIZE:
		case WM_DESTROY:
		{
			if (dmlib_paint::isAnimationEnabled()
				&& pComboboxData->m_cbStyle != CBS_SIMPLE)
			{
				::BufferedPaintStopAllAnimations(hWnd);
			}
			break;
		}

		case WM_ENABLE:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			const auto retVal = ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
			::RedrawWindow(hWnd, nullptr, nullptr, RDW_INVALIDATE);
			return retVal;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Window subclass procedure for custom color for ComboBoxEx' list box and edit control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   Reserved data (unused).
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setComboBoxExCtrlSubclass()
 * @see dmlib::removeComboBoxExCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::ComboBoxExSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	[[maybe_unused]] DWORD_PTR dwRefData
) noexcept
{
	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, ComboBoxExSubclass, uIdSubclass);
			dmlib_hook::GetSysColor::unhook();
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			RECT rcClient{};
			::GetClientRect(hWnd, &rcClient);
			::FillRect(reinterpret_cast<HDC>(wParam), &rcClient, dmlib::getDlgBackgroundBrush());
			return TRUE;
		}

		case WM_CTLCOLOREDIT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}
			return dmlib::onCtlColorCtrl(reinterpret_cast<HDC>(wParam));
		}

		case WM_CTLCOLORLISTBOX:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}
			return dmlib::onCtlColorListbox(wParam, lParam);
		}

		// ComboBoxEx has only one child combo box, so only control-defined notification code is checked.
		// Hooking is done only when list box is about to show. And unhook when list box is closed.
		// This process is used to avoid visual glitches in other GUI.
		case WM_COMMAND:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			switch (HIWORD(wParam))
			{
				case CBN_DROPDOWN:
				{
					dmlib_hook::GetSysColor::hook();
					break;
				}

				case CBN_CLOSEUP:
				{
					dmlib_hook::GetSysColor::unhook();
					break;
				}

				default:
				{
					break;
				}
			}
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Handles custom draw notifications for a list view's header control.
 *
 * Processes `NM_CUSTOMDRAW` message to provide custom color for header text.
 *
 * @param[in] lParam Pointer to `LPNMCUSTOMDRAW`.
 * @return `LRESULT` containing draw flags.
 */
[[nodiscard]] static LRESULT onCustomDrawLVHeader(LPARAM lParam) noexcept
{
	auto* lpnmcd = reinterpret_cast<LPNMCUSTOMDRAW>(lParam);
	switch (lpnmcd->dwDrawStage)
	{
		case CDDS_PREPAINT:
		{
			if (dmlib::isExperimentalActive())
			{
				return CDRF_NOTIFYITEMDRAW;
			}
			return CDRF_DODEFAULT;
		}

		case CDDS_ITEMPREPAINT:
		{
			::SetTextColor(lpnmcd->hdc, dmlib::getDarkerTextColor());

			return CDRF_NEWFONT;
		}

		default:
		{
			return CDRF_DODEFAULT;
		}
	}
}

/**
 * @brief Window subclass procedure for custom color for list view's gridlines and edit control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   Reserved data (unused).
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setListViewCtrlSubclass()
 * @see dmlib::removeListViewCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::ListViewSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	[[maybe_unused]] DWORD_PTR dwRefData
) noexcept
{
	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, ListViewSubclass, uIdSubclass);
			break;
		}

		// For gridlines
		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			const auto lvStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE) & LVS_TYPEMASK;
			const bool isReport = (lvStyle == LVS_REPORT);
			bool hasGridlines = false;
			if (isReport)
			{
				const auto lvExStyle = ListView_GetExtendedListViewStyle(hWnd);
				hasGridlines = (lvExStyle & LVS_EX_GRIDLINES) == LVS_EX_GRIDLINES;
			}

			if (hasGridlines)
			{
				auto const autoHook = dmlib_hook::AutoHook<dmlib_hook::GetSysColor>();
				return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
			}
			break;
		}

		case WM_DPICHANGED_AFTERPARENT:
		{
			dmlib::setDarkListViewCheckboxes(hWnd);
			return 0;
		}

		// For edit control, which is created when renaming/editing items
		case WM_CTLCOLOREDIT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}
			return dmlib::onCtlColorCtrl(reinterpret_cast<HDC>(wParam));
		}

		case WM_ENABLE:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			const bool isDisabled = (wParam == FALSE);
			dmlib::replaceClientEdgeWithBorderSafeEx(hWnd, isDisabled);

			break;
		}

		case WM_NOTIFY:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			if (reinterpret_cast<LPNMHDR>(lParam)->code == NM_CUSTOMDRAW)
			{
				return onCustomDrawLVHeader(lParam);
			}
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Paints a single header control item (column header).
 *
 * Draws the item background (including hot/pressed visuals), optional sort arrow,
 * vertical separator edge, and item text. Uses visual styles (HTHEME) when available;
 * falls back to classic GDI text drawing otherwise.
 *
 * Paint logic:
 * - Draws sort arrows if `HDF_SORTUP` or `HDF_SORTDOWN` is set.
 * - Draws a vertical separator line with alignment between items.
 * - Draws the item text with alignment and pressed offset adjustments.
 * - Uses `DrawThemeTextEx` for themed text drawing, or `DrawText` otherwise.
 *
 * @param[in]   hWnd            Handle to the header control.
 * @param[in]   hdc             Device context to draw into.
 * @param[in]   headerData      Reference to the header's theme, state, and style data.
 * @param[in]   i               Zero-based index of the header item to paint.
 * @param[in]   rcItem          Rect used by Header_GetItemRect.
 * @param[in]   hasGridlines    True when parent ListView displays gridlines.
 * @param[in]   dtto            DTTOPTS for DrawThemeTextEx.
 */
static void paintHeaderItem(
	HWND hWnd,
	HDC hdc,
	const dmlib_subclass::HeaderData& headerData,
	int i,
	RECT& rcItem,
	bool hasGridlines,
	const DTTOPTS& dtto
) noexcept
{
	const HTHEME& hTheme = headerData.m_themeData.getHTheme();

	Header_GetItemRect(hWnd, i, &rcItem);
	const bool isOnItem = ::PtInRect(&rcItem, headerData.m_pt) == TRUE;

	// Different visual styles have different vertical alignments.
	// This part is for header item rectangle.
	if (headerData.m_hasBtnStyle && isOnItem)
	{
		RECT rcTmp{ rcItem };
		if (hasGridlines)
		{
			::OffsetRect(&rcTmp, 1, 0);
		}
		else if (dmlib::isExperimentalActive())
		{
			::OffsetRect(&rcTmp, -1, 0);
		}
		::FillRect(hdc, &rcTmp, dmlib::getHeaderHotBackgroundBrush());
	}

	auto buffer = std::array<wchar_t, MAX_PATH>{};
	HDITEM hdi{};
	hdi.mask = HDI_TEXT | HDI_FORMAT;
	hdi.pszText = buffer.data();
	hdi.cchTextMax = MAX_PATH - 1;

	Header_GetItem(hWnd, i, &hdi);

	// Sort arrows
	if (hTheme != nullptr
		&& ((hdi.fmt & HDF_SORTUP) == HDF_SORTUP
			|| (hdi.fmt & HDF_SORTDOWN) == HDF_SORTDOWN))
	{
		const int iStateID = ((hdi.fmt & HDF_SORTUP) == HDF_SORTUP) ? HSAS_SORTEDUP : HSAS_SORTEDDOWN;
		RECT rcArrow{ rcItem };
		SIZE szArrow{};
		if (SUCCEEDED(::GetThemePartSize(hTheme, hdc, HP_HEADERSORTARROW, iStateID, nullptr, TS_DRAW, &szArrow)))
		{
			rcArrow.bottom = szArrow.cy;
		}

		::DrawThemeBackground(hTheme, hdc, HP_HEADERSORTARROW, iStateID, &rcArrow, nullptr);
	}

	// Aligment for border
	LONG edgeX = rcItem.right;
	if (!hasGridlines)
	{
		--edgeX;
		if (dmlib::isExperimentalActive())
		{
			--edgeX;
		}
	}

	const std::array<POINT, 2> edge{ {
		{ edgeX, rcItem.top },
		{ edgeX, rcItem.bottom }
	} };
	::Polyline(hdc, edge.data(), static_cast<int>(edge.size()));

	// Text draw part

	DWORD dtFlags = DT_VCENTER | DT_SINGLELINE | DT_WORD_ELLIPSIS | DT_HIDEPREFIX;
	if ((hdi.fmt & HDF_RIGHT) == HDF_RIGHT)
	{
		dtFlags |= DT_RIGHT;
	}
	else if ((hdi.fmt & HDF_CENTER) == HDF_CENTER)
	{
		dtFlags |= DT_CENTER;
	}

	static constexpr LONG lOffset = 6;
	static constexpr LONG rOffset = 8;

	rcItem.left += lOffset;
	rcItem.right -= rOffset;

	if (headerData.m_isPressed && isOnItem)
	{
		::OffsetRect(&rcItem, 1, 1);
	}

	if (hTheme != nullptr)
	{
		::DrawThemeTextEx(hTheme, hdc, HP_HEADERITEM, HIS_NORMAL, hdi.pszText, -1, dtFlags, &rcItem, &dtto);
	}
	else
	{
		::DrawText(hdc, hdi.pszText, -1, &rcItem, dtFlags);
	}
}

/**
 * @brief Custom paints a header control.
 *
 * Initializes variables for @ref paintHeaderItem.
 *
 * Paint logic:
 * - Determines if the parent list view is in report mode and has gridlines.
 * - Iterates over all header items
 *
 * @param[in]       hWnd        Handle to the header control.
 * @param[in]       hdc         Device context to draw into.
 * @param[in,out]   headerData  Reference to the header's theme, state, and style data.
 *
 * @see HeaderData
 * @see paintHeaderItem()
 */
static void paintHeader(HWND hWnd, HDC hdc, dmlib_subclass::HeaderData& headerData) noexcept
{
	auto& themeData = headerData.m_themeData;
	const auto& hTheme = themeData.getHTheme();
	const bool hasTheme = themeData.ensureTheme(hWnd);
	auto& fontData = headerData.m_fontData;

	HWND hList = ::GetParent(hWnd);

	HBRUSH hBrush = dmlib::getHeaderBackgroundBrush();
	HPEN hPen = dmlib::getHeaderEdgePen();
	COLORREF clrText = dmlib::getHeaderTextColor();

	const bool isDisabled = (::IsWindowEnabled(hWnd) == FALSE)
		|| (headerData.m_isLVChild && (::IsWindowEnabled(hList) == FALSE));

	if (isDisabled)
	{
		hBrush = dmlib::getDlgBackgroundBrush();
		hPen = dmlib::getDisabledEdgePen();
		clrText = dmlib::getDisabledTextColor();
	}

	::SetBkMode(hdc, TRANSPARENT);
	const auto holdPen = dmlib_paint::GdiObject{ hdc, hPen, true };

	RECT rcHeader{};
	::GetClientRect(hWnd, &rcHeader);
	::FillRect(hdc, &rcHeader, hBrush);

	// Font part

	if (LOGFONT lf{};
		!fontData.hasFont()
		&& hasTheme
		&& SUCCEEDED(::GetThemeFont(hTheme, hdc, HP_HEADERITEM, HIS_NORMAL, TMT_FONT, &lf)))
	{
		fontData.setFont(::CreateFontIndirectW(&lf));
	}

	const auto holdFont = dmlib_paint::GdiObject{
		hdc,
		(fontData.hasFont()) ? fontData.getFont() : reinterpret_cast<HFONT>(::SendMessage(hWnd, WM_GETFONT, 0, 0)),
		true
	};

	DTTOPTS dtto{};
	dtto.dwSize = sizeof(DTTOPTS);
	if (hasTheme)
	{
		dtto.dwFlags = DTT_TEXTCOLOR;
		dtto.crText = clrText;
	}
	else
	{
		::SetTextColor(hdc, clrText);
	}

	// Special handling with gridlines

	bool hasGridlines = false;
	if (headerData.m_isLVChild
		&& (::GetWindowLongPtr(hList, GWL_STYLE) & LVS_TYPEMASK) == LVS_REPORT)
	{
		const auto lvExStyle = ListView_GetExtendedListViewStyle(hList);
		hasGridlines = (lvExStyle & LVS_EX_GRIDLINES) == LVS_EX_GRIDLINES;
	}

	const auto count = Header_GetItemCount(hWnd);
	RECT rcItem{};
	for (int i = 0; i < count; i++)
	{
		paintHeaderItem(hWnd, hdc, headerData, i, rcItem, hasGridlines, dtto);
	}
}

/**
 * @brief Window subclass procedure for owner drawn header control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   HeaderData instance.
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setHeaderCtrlSubclass()
 * @see dmlib::removeHeaderCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::HeaderSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) noexcept
{
	auto* pHeaderData = reinterpret_cast<HeaderData*>(dwRefData);
	auto& themeData = pHeaderData->m_themeData;
	const auto& hMemDC = pHeaderData->m_bufferData.getHMemDC();

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, HeaderSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<HeaderData>(pHeaderData);
			u_ptrData.reset();
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled() || !themeData.ensureTheme(hWnd))
			{
				break;
			}

			// Do not erase to avoid flickering, background is painted in `WM_PAINT`
			if (reinterpret_cast<HDC>(wParam) != hMemDC)
			{
				return FALSE;
			}
			return TRUE;
		}

		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			PAINTSTRUCT ps{};
			HDC hdc = ::BeginPaint(hWnd, &ps);

			if (!dmlib_paint::isRectValid(ps.rcPaint))
			{
				::EndPaint(hWnd, &ps);
				return 0;
			}

			dmlib_paint::PaintWithBuffer<HeaderData>(*pHeaderData, hdc, ps,
				[&]() noexcept { paintHeader(hWnd, hMemDC, *pHeaderData); },
				hWnd);

			::EndPaint(hWnd, &ps);
			return 0;
		}

		case WM_DPICHANGED_AFTERPARENT:
		{
			// Theme is opened again on next use
			themeData.closeTheme();
			return 0;
		}

		case WM_THEMECHANGED:
		{
			themeData.closeTheme();
			break;
		}

		case WM_LBUTTONDOWN:
		{
			// Items have hot and pressed state only with `HDS_BUTTONS` style
			if (!pHeaderData->m_hasBtnStyle)
			{
				break;
			}

			pHeaderData->m_isPressed = true;
			break;
		}

		case WM_LBUTTONUP:
		{
			if (!pHeaderData->m_hasBtnStyle)
			{
				break;
			}

			pHeaderData->m_isPressed = false;
			break;
		}

		case WM_MOUSEMOVE:
		{
			// Cursor position is not updated while an item is pressed
			if (!pHeaderData->m_hasBtnStyle || pHeaderData->m_isPressed)
			{
				break;
			}

			TRACKMOUSEEVENT tme{};

			if (!pHeaderData->m_isHot)
			{
				tme.cbSize = sizeof(TRACKMOUSEEVENT);
				tme.dwFlags = TME_LEAVE; // to get `WM_MOUSELEAVE`
				tme.hwndTrack = hWnd;

				::TrackMouseEvent(&tme);

				pHeaderData->m_isHot = true;
			}

			pHeaderData->m_pt.x = GET_X_LPARAM(lParam);
			pHeaderData->m_pt.y = GET_Y_LPARAM(lParam);

			::InvalidateRect(hWnd, nullptr, FALSE);
			break;
		}

		case WM_MOUSELEAVE:
		{
			if (!pHeaderData->m_hasBtnStyle)
			{
				break;
			}

			const auto retVal = ::DefSubclassProc(hWnd, uMsg, wParam, lParam);

			// Move the saved cursor position outside of all items
			pHeaderData->m_isHot = false;
			pHeaderData->m_pt.x = LONG_MIN;
			pHeaderData->m_pt.y = LONG_MIN;

			::InvalidateRect(hWnd, nullptr, TRUE);

			return retVal;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Custom paints a status bar control.
 *
 * Draws the background, text, part separators, and optional size grip using
 * custom brushes, pens, and fonts. Supports owner-drawn parts and adapts
 * to the control's style flags and part configuration.
 * In simple mode (`SB_SIMPLE`) only one text is drawn over the whole client area.
 *
 * @param[in]       hWnd            Handle to the status bar control.
 * @param[in]       hdc             Device context to paint into.
 * @param[in,out]   statusBarData   Reference to the control's theme, buffer, and font data.
 *
 * @see StatusBarData
 */
static void paintStatusBar(HWND hWnd, HDC hdc, dmlib_subclass::StatusBarData& statusBarData) DMLIB_BUF_NOEXCEPT
{
	struct
	{
		int : sizeof(int) * CHAR_BIT; // horizontal not used
		int vertical = 0;
		int between = 0;
	} borders{};

	::SendMessage(hWnd, SB_GETBORDERS, 0, reinterpret_cast<LPARAM>(&borders));

	const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
	const bool hasSizeGrip = (nStyle & SBARS_SIZEGRIP) == SBARS_SIZEGRIP;

	const auto holdPen = dmlib_paint::GdiObject{ hdc, dmlib::getEdgePen(), true };
	const auto holdFont = dmlib_paint::GdiObject{ hdc, statusBarData.m_fontData.getFont(), true };

	::SetBkMode(hdc, TRANSPARENT);
	::SetTextColor(hdc, dmlib::getTextColor());

	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);

	::FillRect(hdc, &rcClient, dmlib::getBackgroundBrush());

	// In simple mode `SB_GETPARTS` still returns number of hidden parts, `SB_GETRECT` fails,
	// and text messages use simple mode text for any part.
	const bool isSimple = ::SendMessage(hWnd, SB_ISSIMPLE, 0, 0) != FALSE;
	const auto nParts = isSimple ? 1 : static_cast<int>(::SendMessage(hWnd, SB_GETPARTS, 0, 0));
	DMLIB_BUF_WSTRING str;
	RECT rcPart{};
	RECT rcIntersect{};
	// no edge before size grip
	const int iLastDiv = nParts - (hasSizeGrip ? 1 : 0);
	// Don't draw edge in simple mode or if there is only one part without size grip.
	const bool drawEdge = !isSimple && (nParts >= 2 || !hasSizeGrip);
	for (int i = 0; i < nParts; ++i)
	{
		if (isSimple)
		{
			rcPart = rcClient;
			rcPart.top += borders.vertical;
		}
		else
		{
			::SendMessage(hWnd, SB_GETRECT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&rcPart));
		}

		if (::IntersectRect(&rcIntersect, &rcPart, &rcClient) == FALSE)
		{
			continue;
		}

		if (drawEdge && (i < iLastDiv))
		{
			const std::array<POINT, 2> edges{ {
				{ rcPart.right - borders.between, rcPart.top + 1 },
				{ rcPart.right - borders.between, rcPart.bottom - 3 }
			} };
			::Polyline(hdc, edges.data(), static_cast<int>(edges.size()));
		}

		rcPart.left += borders.between;
		rcPart.right -= borders.vertical;

		const auto retValLen = ::SendMessage(hWnd, SB_GETTEXTLENGTH, static_cast<WPARAM>(i), 0);
		const DWORD cchText = LOWORD(retValLen);

		str.resize(static_cast<size_t>(cchText) + 1);
		const auto retValText = ::SendMessage(hWnd, SB_GETTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(str.data()));

		// With `SBT_OWNERDRAW` flag parent will draw status bar.
		if (cchText == 0 && (HIWORD(retValLen) & SBT_OWNERDRAW) != 0)
		{
			const auto id = static_cast<UINT>(::GetDlgCtrlID(hWnd));
			DRAWITEMSTRUCT dis{
				0,
				id,
				static_cast<UINT>(i),
				0,
				0,
				hWnd,
				hdc,
				rcPart,
				static_cast<ULONG_PTR>(retValText)
			};

			::SendMessage(::GetParent(hWnd), WM_DRAWITEM, id, reinterpret_cast<LPARAM>(&dis));
		}
		else
		{
			::DrawText(hdc, str.c_str(), -1, &rcPart, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
		}
	}

#if 0 // for horizontal edge
	POINT edgeHor[]{
		{rcClient.left, rcClient.top},
		{rcClient.right, rcClient.top}
	};
	::Polyline(hdc, edgeHor, _countof(edgeHor));
#endif

		// draw optional size grip
	if (hasSizeGrip)
	{
		if (auto& themeData = statusBarData.m_themeData;
			themeData.ensureTheme(hWnd))
		{
			const auto& hTheme = themeData.getHTheme();
			SIZE szGrip{};
			::GetThemePartSize(hTheme, hdc, SP_GRIPPER, 0, &rcClient, TS_DRAW, &szGrip);
			RECT rcGrip{ rcClient };
			rcGrip.left = rcGrip.right - szGrip.cx;
			rcGrip.top = rcGrip.bottom - szGrip.cy;
			::DrawThemeBackground(hTheme, hdc, SP_GRIPPER, 0, &rcGrip, nullptr);
		}
	}
}

/**
 * @brief Window subclass procedure for owner drawn status bar control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   StatusBarData instance.
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setStatusBarCtrlSubclass()
 * @see dmlib::removeStatusBarCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::StatusBarSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) DMLIB_BUF_NOEXCEPT
{
	auto* pStatusBarData = reinterpret_cast<StatusBarData*>(dwRefData);
	auto& themeData = pStatusBarData->m_themeData;
	const auto& hMemDC = pStatusBarData->m_bufferData.getHMemDC();

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, StatusBarSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<StatusBarData>(pStatusBarData);
			u_ptrData.reset();
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled() || !themeData.ensureTheme(hWnd))
			{
				break;
			}

			if (reinterpret_cast<HDC>(wParam) != hMemDC)
			{
				return FALSE;
			}
			return TRUE;
		}

		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			PAINTSTRUCT ps{};
			HDC hdc = ::BeginPaint(hWnd, &ps);

			if (!dmlib_paint::isRectValid(ps.rcPaint))
			{
				::EndPaint(hWnd, &ps);
				return 0;
			}

			dmlib_paint::PaintWithBuffer<StatusBarData>(*pStatusBarData, hdc, ps,
				[&]() DMLIB_BUF_NOEXCEPT { paintStatusBar(hWnd, hMemDC, *pStatusBarData); },
				hWnd);

			::EndPaint(hWnd, &ps);
			return 0;
		}

		case WM_DPICHANGED_AFTERPARENT:
		case WM_THEMECHANGED:
		{
			themeData.closeTheme();

			const auto lf = LOGFONT{ dmlib_dpi::getSysFontForDpi(::GetParent(hWnd), dmlib_dpi::FontType::status) };
			pStatusBarData->m_fontData.setFont(::CreateFontIndirectW(&lf));

			if (uMsg != WM_THEMECHANGED)
			{
				return 0;
			}
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Calculates the filled and empty portions of a progress bar based on its current position.
 *
 * Retrieves the current progress position and range using `PBM_GETPOS` and `PBM_GETRANGE`,
 * then computes two rectangles:
 * - `rcFilled`: the portion of the progress bar that is filled.
 * - `rcEmpty`: the remaining portion that is unfilled.
 *
 * Horizontal progress bar is filled from left to right, vertical from bottom to top.
 * The function modifies `rcEmpty->left` or `rcEmpty->bottom` to avoid overpainting the filled area.
 *
 * @param[in]   hWnd        Handle to the progress bar control.
 * @param[in]   rcEmpty     Pointer to the full client rectangle of the progress bar (in/out).
 * @param[in]   rcFilled    Pointer to a rectangle that will receive the filled portion (out).
 * @param[in]   isVertical  Whether the progress bar has `PBS_VERTICAL` style.
 */
static void getProgressBarRects(HWND hWnd, RECT* rcEmpty, RECT* rcFilled, bool isVertical) noexcept
{
	const auto pos = static_cast<int>(::SendMessage(hWnd, PBM_GETPOS, 0, 0));

	PBRANGE range{};
	::SendMessage(hWnd, PBM_GETRANGE, TRUE, reinterpret_cast<LPARAM>(&range));
	const int iMin = range.iLow;

	const int currPos = pos - iMin;
	if (currPos != 0)
	{
		const double filledRatio = static_cast<double>(currPos) / (range.iHigh - iMin);
		*rcFilled = *rcEmpty;

		// change empty part to avoid painting under filled part
		if (isVertical)
		{
			const int totalHeight = rcEmpty->bottom - rcEmpty->top;
			rcFilled->top = rcEmpty->bottom - static_cast<int>(filledRatio * totalHeight);
			rcEmpty->bottom = rcFilled->top;
		}
		else
		{
			const int totalWidth = rcEmpty->right - rcEmpty->left;
			rcFilled->right = rcEmpty->left + static_cast<int>(filledRatio * totalWidth);
			rcEmpty->left = rcFilled->right;
		}
	}
}

/**
 * @brief Custom paints a progress bar control with dark mode styling.
 *
 * Draws the progress bar frame, filled portion, and background using custom
 * brushes and themed drawing. Uses the current progress state to determine the
 * visual style (e.g., normal, paused, error).
 *
 * @param[in]   hWnd            Handle to the progress bar control.
 * @param[in]   hdc             Device context to paint into.
 * @param[in]   progressBarData Reference to the control's theme and state data.
 *
 * @see ProgressBarData
 * @see dmlib::getProgressBarRects()
 */
static void paintProgressBar(HWND hWnd, HDC hdc, const dmlib_subclass::ProgressBarData& progressBarData) noexcept
{
	const auto& hTheme = progressBarData.m_themeData.getHTheme();

	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);

	dmlib_paint::paintRoundFrameRect(hdc, rcClient, dmlib::getEdgePen(), 0, 0);

	::InflateRect(&rcClient, -1, -1);
	rcClient.left = 1;

	const bool isVertical = (::GetWindowLongPtr(hWnd, GWL_STYLE) & PBS_VERTICAL) == PBS_VERTICAL;

	RECT rcFill{};
	getProgressBarRects(hWnd, &rcClient, &rcFill, isVertical);
	::DrawThemeBackground(hTheme, hdc, isVertical ? PP_FILLVERT : PP_FILL, progressBarData.m_iStateID, &rcFill, nullptr);
	::FillRect(hdc, &rcClient, dmlib::getCtrlBackgroundBrush());
}

/**
 * @brief Get progress bar state when handling `PBM_SETSTATE` message.
 *
 * @param[in] wParam State of the progress bar.
 * @return int Fill state enum of the progress bar.
 *
 * @see dmlib_subclass::ProgressBarSubclass()
 */
[[nodiscard]] static int getProgressBarState(WPARAM wParam) noexcept
{
	switch (wParam)
	{
		case PBST_NORMAL:
		{
			return PBFS_NORMAL; // green
		}

		case PBST_ERROR:
		{
			return  PBFS_ERROR; // red
		}

		case PBST_PAUSED:
		{
			return PBFS_PAUSED; // yellow
		}

		default:
		{
			return PBFS_PARTIAL; // cyan
		}
	}
}

/**
 * @brief Window subclass procedure for owner drawn progress bar control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   ProgressBarData instance.
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setProgressBarCtrlSubclass()
 * @see dmlib::removeProgressBarCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::ProgressBarSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) noexcept
{
	auto* pProgressBarData = reinterpret_cast<ProgressBarData*>(dwRefData);
	auto& themeData = pProgressBarData->m_themeData;
	const auto& hMemDC = pProgressBarData->m_bufferData.getHMemDC();

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, ProgressBarSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<ProgressBarData>(pProgressBarData);
			u_ptrData.reset();
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled() || !themeData.ensureTheme(hWnd))
			{
				break;
			}

			if (reinterpret_cast<HDC>(wParam) != hMemDC)
			{
				return FALSE;
			}
			return TRUE;
		}

		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			PAINTSTRUCT ps{};
			HDC hdc = ::BeginPaint(hWnd, &ps);

			if (!dmlib_paint::isRectValid(ps.rcPaint))
			{
				::EndPaint(hWnd, &ps);
				return 0;
			}

			dmlib_paint::PaintWithBuffer<ProgressBarData>(*pProgressBarData, hdc, ps,
				[&]() noexcept { paintProgressBar(hWnd, hMemDC, *pProgressBarData); },
				hWnd);

			::EndPaint(hWnd, &ps);
			return 0;
		}

		case WM_DPICHANGED_AFTERPARENT:
		{
			themeData.closeTheme();
			return 0;
		}

		case WM_THEMECHANGED:
		{
			themeData.closeTheme();
			break;
		}

		case PBM_SETSTATE:
		{
			pProgressBarData->m_iStateID = getProgressBarState(wParam);
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Checks if the system draws the text of a static control embossed when it is disabled.
 *
 * Icon, bitmap, owner drawn, and frame types have no such text, and `SS_SIMPLE` text is never embossed.
 *
 * @param[in] nStyle Window style of the static control.
 * @return `true` if the control has one of the affected text types.
 *
 * @see dmlib_subclass::StaticTextSubclass()
 */
[[nodiscard]] static bool hasEmbossedDisabledText(LONG_PTR nStyle) noexcept
{
	switch (nStyle & SS_TYPEMASK)
	{
		case SS_LEFT:
		case SS_CENTER:
		case SS_RIGHT:
		case SS_LEFTNOWORDWRAP:
		{
			return true;
		}

		default:
		{
			return false;
		}
	}
}

/**
 * @brief Window subclass procedure for better disabled state appearence for static control with text.
 *
 * The system draws disabled text embossed, with a light offset shadow that is visible on a dark background.
 * To avoid it, in dark mode `WS_DISABLED` is cleared while the control draws itself, so the text is laid out
 * by the system as usual, but with the color set via `WM_CTLCOLORSTATIC`.
 * In light and classic mode the control keeps the standard disabled appearance.
 *
 * Handles:
 * - `WM_ENABLE` to store the enabled state used for the text color, and to redraw the control.
 * - `WM_PAINT` and `WM_PRINTCLIENT` to draw the disabled text in dark mode.
 * - `WM_SETTEXT` and `WM_UPDATEUISTATE` for the same reason, the system can draw the text
 *   directly while handling them, without `WM_PAINT`.
 *
 * Cleans up subclass on `WM_NCDESTROY`
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   StaticTextData instance.
 * @return LRESULT Result of message processing.
 *
 * @note While the control is being drawn, `IsWindowEnabled` returns `TRUE` for it.
 *
 * @see hasEmbossedDisabledText()
 * @see dmlib::onCtlColorDlgStaticText()
 * @see dmlib::setStaticTextCtrlSubclass()
 * @see dmlib::removeStaticTextCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::StaticTextSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
) noexcept
{
	auto* pStaticTextData = reinterpret_cast<StaticTextData*>(dwRefData);

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, StaticTextSubclass, uIdSubclass);
			auto u_ptrData = std::unique_ptr<StaticTextData>(pStaticTextData);
			u_ptrData.reset();
			break;
		}

		case WM_ENABLE:
		{
			pStaticTextData->m_isEnabled = (wParam == TRUE);

			const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
			const bool hideDisabledStyle = !pStaticTextData->m_isEnabled
				&& dmlib::isEnabled()
				&& dmlib::isThemeDark();
			if (hideDisabledStyle)
			{
				::SetWindowLongPtr(hWnd, GWL_STYLE, nStyle & ~WS_DISABLED);
			}

			RECT rcClient{};
			::GetClientRect(hWnd, &rcClient);
			::MapWindowPoints(hWnd, ::GetParent(hWnd), reinterpret_cast<LPPOINT>(&rcClient), 2);
			// RDW_ALLCHILDREN is needed if the parent has WS_CLIPCHILDREN, otherwise the control is not redrawn.
			::RedrawWindow(::GetParent(hWnd), &rcClient, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);

			if (hideDisabledStyle)
			{
				::SetWindowLongPtr(hWnd, GWL_STYLE, nStyle | WS_DISABLED);
			}

			return 0;
		}

		case WM_PRINTCLIENT:
		case WM_PAINT:
		case WM_SETTEXT:
		case WM_UPDATEUISTATE:
		{
			const auto nStyle = ::GetWindowLongPtr(hWnd, GWL_STYLE);
			if (!dmlib::isEnabled()
				|| !dmlib::isThemeDark()
				|| (nStyle & WS_DISABLED) == 0
				|| !hasEmbossedDisabledText(nStyle))
			{
				break;
			}

			pStaticTextData->m_isEnabled = false;

			::SetWindowLongPtr(hWnd, GWL_STYLE, nStyle & ~WS_DISABLED);
			const auto retVal = ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
			::SetWindowLongPtr(hWnd, GWL_STYLE, ::GetWindowLongPtr(hWnd, GWL_STYLE) | WS_DISABLED);
			return retVal;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Custom paints a IP address control.
 *
 * Draws the IP address background and dot separators.
 *
 * @param[in]   hWnd    Handle to the IP address control.
 * @param[in]   hdc     Device context to paint into.
 *
 * @see dmlib_subclass::IPAddressSubclass()
 */
static void paintIPAddress(HWND hWnd, HDC hdc) noexcept
{
	const bool isEnabled = ::IsWindowEnabled(hWnd) == TRUE;

	RECT rcClient{};
	::GetClientRect(hWnd, &rcClient);

	if (isEnabled)
	{
		::FillRect(hdc, &rcClient, dmlib::getCtrlBackgroundBrush());
		::SetTextColor(hdc, dmlib::getDarkerTextColor());
		::SetBkColor(hdc, dmlib::getCtrlBackgroundColor());
	}
	else
	{
		::FillRect(hdc, &rcClient, dmlib::getDlgBackgroundBrush());
		::SetTextColor(hdc, dmlib::getDisabledTextColor());
		::SetBkColor(hdc, dmlib::getDlgBackgroundColor());
	}

	RECT rcDot{ rcClient };
	::InflateRect(&rcDot, -1, 0);
	const LONG wSection = ((rcDot.right - rcDot.left) / 4);
	rcDot.right = rcDot.left + (2 * wSection);
	::OffsetRect(&rcDot, 0, -1);

	const auto holdFont = dmlib_paint::GdiObject{ hdc, reinterpret_cast<HFONT>(::SendMessage(hWnd, WM_GETFONT, 0, 0)), true };
	static constexpr UINT dtFlags = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;

	for (int i = 0; i < 3; ++i)
	{
		::DrawText(hdc, L".", -1, &rcDot, dtFlags);
		rcDot.left += wSection;
		rcDot.right += wSection;
	}
}

/**
 * @brief Window subclass procedure for custom color for IP address control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   Reserved data (unused).
 * @return LRESULT Result of message processing.
 *
 * @see dmlib_subclass::paintIPAddress()
 * @see dmlib::setIPAddressCtrlSubclass()
 * @see dmlib::removeIPAddressCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::IPAddressSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	[[maybe_unused]] DWORD_PTR dwRefData
) noexcept
{
	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, IPAddressSubclass, uIdSubclass);
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			RECT rcClient{};
			::GetClientRect(hWnd, &rcClient);
			::FillRect(
				reinterpret_cast<HDC>(wParam),
				&rcClient,
				(::IsWindowEnabled(hWnd) == TRUE)
					? dmlib::getCtrlBackgroundBrush()
					: dmlib::getDlgBackgroundBrush());
			return TRUE;
		}

		case WM_CTLCOLOREDIT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}
			return dmlib::onCtlColorCtrl(reinterpret_cast<HDC>(wParam));
		}

		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			PAINTSTRUCT ps{};
			HDC hdc = ::BeginPaint(hWnd, &ps);

			paintIPAddress(hWnd, hdc);

			::EndPaint(hWnd, &ps);
			return 0;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Window subclass procedure for custom color for hot key control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   Reserved data (unused).
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setHotKeyCtrlSubclass()
 * @see dmlib::removeHotKeyCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::HotKeySubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	[[maybe_unused]] DWORD_PTR dwRefData
) noexcept
{
	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, HotKeySubclass, uIdSubclass);
			break;
		}

		case WM_ERASEBKGND:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			RECT rcClient{};
			::GetClientRect(hWnd, &rcClient);
			::FillRect(reinterpret_cast<HDC>(wParam), &rcClient, dmlib::getCtrlBackgroundBrush());
			return TRUE;
		}

		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			if (const auto autoHook = dmlib_hook::AutoHook<dmlib_hook::GetSysColor>();
				autoHook)
			{
				return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
			}
			break;
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

/**
 * @brief Window subclass procedure for custom color for date time picker control.
 *
 * @param[in]   hWnd        Window handle being subclassed.
 * @param[in]   uMsg        Message identifier.
 * @param[in]   wParam      Message-specific data.
 * @param[in]   lParam      Message-specific data.
 * @param[in]   uIdSubclass Subclass identifier.
 * @param[in]   dwRefData   Reserved data (unused).
 * @return LRESULT Result of message processing.
 *
 * @see dmlib::setDTPCtrlSubclass()
 * @see dmlib::removeDTPCtrlSubclass()
 */
LRESULT CALLBACK dmlib_subclass::DTPSubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	[[maybe_unused]] DWORD_PTR dwRefData
) noexcept
{
	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, DTPSubclass, uIdSubclass);
			break;
		}

		case WM_PAINT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}

			if (const auto autoHook = dmlib_hook::AutoHook<dmlib_hook::GetSysColor>();
				autoHook)
			{
				return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
			}
			break;
		}

		// for DTS_APPCANPARSE style
		case WM_CTLCOLOREDIT:
		{
			if (!dmlib::isEnabled())
			{
				break;
			}
			return dmlib::onCtlColorCtrl(reinterpret_cast<HDC>(wParam));
		}

		default:
		{
			break;
		}
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}
