// Two-language layer (English by default / Russian) for the GUI chrome and for
// the solver report. The GUI uses typed ids (I18n::w / I18n::n); the solver log
// is produced in Russian inside Solver and passed through I18n::ruToEn() at the
// single log choke point, so one dictionary drives both.
#ifndef KANGAROO_I18N_H
#define KANGAROO_I18N_H

#include <string>

enum Lang
{
	LANG_EN = 0,
	LANG_RU = 1
};

enum StrId
{
	// section titles
	S_G1, S_G2, S_G3, S_G4, S_G5, S_CIRCLE, S_BAR,
	// input mode items
	S_MODE0, S_MODE1, S_MODE2,
	// data hints
	S_HINT_X, S_HINT_COMP, S_HINT_QY,
	// range
	S_CHK_POW2, S_CHK_AUTOX, S_CHK_TDR, S_LBL_MIN_POW2, S_LBL_MAX_POW2, S_LBL_MIN, S_LBL_MAX,
	S_HINT_RANGE_POW2, S_HINT_RANGE_HEX, S_HINT_RANGE_AUTO,
	// parameter labels
	S_LBL_K, S_LBL_DP, S_LBL_ITER, S_LBL_STEP, S_LBL_TAME, S_LBL_WILD,
	S_LBL_TAME_MODE, S_LBL_WILD_MODE, S_LBL_DIR, S_LBL_DPG, S_LBL_GPU,
	S_LBL_TBL, S_LBL_RULE, S_LBL_RNG, S_LBL_WSTEP, S_LBL_TSPAN, S_LBL_TSTART,
	S_LBL_WSTEPABS,
	// parameter values
	S_TAME_MODE0, S_TAME_MODE1, S_WILD_MODE0, S_WILD_MODE1, S_DIR0, S_DIR1,
	S_DIR2, S_DIR3,
	S_DPG0, S_DPG1,
	S_TBL0, S_TBL1, S_TBL2, S_TBL3, S_TBL4, S_TBL5, S_TBL6,
	S_RULE0, S_RULE1, S_RULE2, S_RULE3, S_RULE4, S_RULE5, S_RULE6, S_RULE7,
	S_RNG0, S_RNG1, S_RNG2, S_RNG3,
	S_WSTEP0, S_WSTEP1, S_WSTEP2, S_WSTEP3, S_WSTEP4, S_WSTEP5,
	S_WSTEP6, S_WSTEP7, S_WSTEP8, S_WSTEP9, S_WSTEP10,
	S_WSTEP11, S_WSTEP12, S_WSTEP13, S_WSTEP14, S_WSTEP15, S_WSTEP_MAN,
	S_SPAN0, S_SPAN1, S_SPAN2, S_SPAN3, S_SPAN4, S_SPAN5, S_SPAN6, S_SPAN7,
	S_TSTART0, S_TSTART1, S_TSTART2, S_TSTART3, S_TSTART4, S_TSTART5,
	S_TSTART6, S_TSTART7,
	// buttons / windows
	S_BTN_GPU, S_BTN_TBLEDIT, S_BTN_AUTO, S_BTN_START, S_BTN_STOP, S_BTN_CLEAR,
	S_BTN_COPYLOG,
	S_BTN_LEGEND, S_WND_LEGEND, S_WND_TBLED, S_BTN_CLOSE, S_BTN_APPLY, S_BTN_RESET,
	S_BTN_ABOUT, S_WND_ABOUT, S_ABOUT_P1, S_ABOUT_VER, S_ABOUT_P2, S_ABOUT_DONATE,
	S_ABOUT_THANKS, S_BTN_COPY, S_ABOUT_COPIED,
	S_LBL_VALUE, S_LBL_LOG2,
	// table editor
	S_TE_POW2, S_TE_SCALAR, S_TE_EDITED, S_TE_LOG2,
	// statuses / progress
	S_ST_READY, S_ST_INIT, S_ST_BADINPUT, S_ST_FOUND, S_ST_SET, S_ST_NOTFOUND,
	S_ST_SETTING, S_ST_ERROR, S_PROGRESS_JUMPS, S_PROGRESS_PER_SEC, S_ST_STOPPING,
	// log messages emitted by the GUI
	S_LOG_TITLE, S_LOG_SUB, S_LOG_RDRAND_ON, S_LOG_RDRAND_OFF, S_LOG_ADVICE,
	S_LOG_NO_CUDA, S_LOG_RNG, S_LOG_TBL_SHAPE, S_LOG_RULE_SEL, S_LOG_WSTEP,
	S_LOG_TSPAN, S_LOG_TSTART, S_LOG_AUTORANGE, S_LOG_AUTOPARAMS, S_LOG_SAVED,
	S_LOG_SAVE_WARN, S_LOG_SAVE_PARTIAL, S_LOG_Q_NOT_ON_CURVE, S_LOG_NEED_RANGE,
	S_LOG_X_OUTSIDE, S_LOG_RANGE_AUTO, S_LOG_RANGE_MANUAL, S_LOG_TBL_EDIT, S_LOG_SECTOR,
	S_LOG_COPIED,
	// circle legend
	S_CIRCLE_TAME, S_CIRCLE_WILD, S_CIRCLE_OUTSIDE, S_CIRCLE_NODATA, S_CIRCLE_NOX,
	// circle panel settings (sample density + dot size)
	S_CIRCLE_PTS, S_CIRCLE_DOT,
	S_CPTS0, S_CPTS1, S_CPTS2, S_CPTS3, S_CPTS4, S_CPTS5, S_CPTS6, S_CPTS7,
	S_CDOT0, S_CDOT1, S_CDOT2, S_CDOT3,
	S_COUNT_
};

namespace I18n
{
	int lang();                          // current global language
	void setLang(int lang);
	const char* langCode(int lang);      // "EN" / "RU"

	const char* n(int id, int lang);     // UTF-8 text
	const char* n(int id);
	const std::wstring& w(int id, int lang);
	const std::wstring& w(int id);

	// Translates a Russian solver-log line/phrase to English (no-op for RU).
	void ruToEn(std::string& s);
	void ruToEn(std::string& s, int lang);
}

#endif // KANGAROO_I18N_H
