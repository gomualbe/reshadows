/* ReShadows -- the launcher's texts in the languages of the European game. */
#ifndef RS_I18N_H
#define RS_I18N_H

typedef enum { RS_LANG_EN, RS_LANG_FR, RS_LANG_DE, RS_LANG_ES, RS_LANG_IT, RS_LANG_N } rs_lang;

void rs_i18n_set(int lang);
/* The system's language when the game has it, else English. */
int rs_i18n_system(void);
/* The code writes its texts in Italian; this gives them in the chosen language (or back unchanged
 * when they are not in the table: names, numbers). Everything drawn goes through it in text.c, so
 * only texts that are formatted or printed need an explicit call. */
const char *rs_tr(const char *it);

#endif
