#pragma once

#include <QFont>

// Use logical pixels for the compact dashboard, including text measured for elision.
inline QFont dashboardSecondaryFont(QFont font)
{
    font.setLetterSpacing(QFont::AbsoluteSpacing,0.4);
    return font;
}
