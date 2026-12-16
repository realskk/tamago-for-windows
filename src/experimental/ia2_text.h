/*************************************************************************
 *
 *  File Name (AccessibleText.idl)
 *
 *  IAccessible2 IDL Specification
 *
 *  Copyright (c) 2007, 2013 Linux Foundation
 *  Copyright (c) 2006 IBM Corporation
 *  Copyright (c) 2000, 2006 Sun Microsystems, Inc.
 *  All rights reserved.
 *
 *
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions
 *  are met:
 *
 *   1. Redistributions of source code must retain the above copyright
 *      notice, this list of conditions and the following disclaimer.
 *
 *   2. Redistributions in binary form must reproduce the above
 *      copyright notice, this list of conditions and the following
 *      disclaimer in the documentation and/or other materials
 *      provided with the distribution.
 *
 *   3. Neither the name of the Linux Foundation nor the names of its
 *      contributors may be used to endorse or promote products
 *      derived from this software without specific prior written
 *      permission.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
 *  CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
 *  INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 *  MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 *  DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
 *  CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 *  SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 *  NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 *  LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 *  HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 *  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
 *  OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE,
 *  EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 *  This BSD License conforms to the Open Source Initiative "Simplified
 *  BSD License" as published at:
 *  http://www.opensource.org/licenses/bsd-license.php
 *
 *  IAccessible2 is a trademark of the Linux Foundation. The IAccessible2
 *  mark may be used in accordance with the Linux Foundation Trademark
 *  Policy to indicate compliance with the IAccessible2 specification.
 *
 ************************************************************************/

// C++ interface declarations derived from AccessibleText.idl; no implementation.
// Source SHA256: 5705c62142023c08b442880f5a2b621664829c5f9c9582c6691ff7b7e2522ee1
#pragma once
#include <oleacc.h>
namespace wnn::ia2 {
enum IA2TextBoundaryType {

  IA2_TEXT_BOUNDARY_CHAR,


  IA2_TEXT_BOUNDARY_WORD,


  IA2_TEXT_BOUNDARY_SENTENCE,


  IA2_TEXT_BOUNDARY_PARAGRAPH,


  IA2_TEXT_BOUNDARY_LINE,


  IA2_TEXT_BOUNDARY_ALL
};
enum IA2ScrollType {


  IA2_SCROLL_TYPE_TOP_LEFT,


  IA2_SCROLL_TYPE_BOTTOM_RIGHT,


  IA2_SCROLL_TYPE_TOP_EDGE,


  IA2_SCROLL_TYPE_BOTTOM_EDGE,


  IA2_SCROLL_TYPE_LEFT_EDGE,


  IA2_SCROLL_TYPE_RIGHT_EDGE,


  IA2_SCROLL_TYPE_ANYWHERE
};
enum IA2CoordinateType {

  /// The coordinates are relative to the screen.
  IA2_COORDTYPE_SCREEN_RELATIVE,


  IA2_COORDTYPE_PARENT_RELATIVE

};
struct IA2TextSegment {BSTR text;long start;long end;};
MIDL_INTERFACE("24FD2FFB-3AAD-4a08-8335-A3AD89C0FB4B") IAccessibleText : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE addSelection(long startOffset, long endOffset) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_attributes(long offset, long *startOffset, long *endOffset, BSTR *textAttributes) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_caretOffset(long *offset) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_characterExtents(long offset, IA2CoordinateType coordType, long *x, long *y, long *width, long *height) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_nSelections(long *nSelections) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_offsetAtPoint(long x, long y, IA2CoordinateType coordType, long *offset) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_selection(long selectionIndex, long *startOffset, long *endOffset) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_text(long startOffset, long endOffset, BSTR *text) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_textBeforeOffset(long offset, IA2TextBoundaryType boundaryType, long *startOffset, long *endOffset, BSTR *text) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_textAfterOffset(long offset, IA2TextBoundaryType boundaryType, long *startOffset, long *endOffset, BSTR *text) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_textAtOffset(long offset, IA2TextBoundaryType boundaryType, long *startOffset, long *endOffset, BSTR *text) = 0;
    virtual HRESULT STDMETHODCALLTYPE removeSelection(long selectionIndex) = 0;
    virtual HRESULT STDMETHODCALLTYPE setCaretOffset(long offset) = 0;
    virtual HRESULT STDMETHODCALLTYPE setSelection(long selectionIndex, long startOffset, long endOffset) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_nCharacters(long *nCharacters) = 0;
    virtual HRESULT STDMETHODCALLTYPE scrollSubstringTo(long startIndex, long endIndex, IA2ScrollType scrollType) = 0;
    virtual HRESULT STDMETHODCALLTYPE scrollSubstringToPoint(long startIndex, long endIndex, IA2CoordinateType coordinateType, long x, long y) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_newText(IA2TextSegment *newText) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_oldText(IA2TextSegment *oldText) = 0;
};
}
