/* Area Play - Mes stats, trophees et bilan de l'annee (1.3). Partie de main.c (incluse par lui, ne pas compiler seule).
 *
 * Le temps par jeu existait deja (stats.bin : lancements, temps total, premiere partie). En plus, chaque partie est
 * notee (debut, duree, jeu) dans ux0:data/AreaPlay/stats/principal/vita.json : un fichier par appareil et par profil,
 * pour additionner plus tard ceux des autres appareils sans conflit (heures en millisecondes depuis 1970).
 * Page Mes stats (menu de gauche) : resume, classements, paliers (X : trophees), habitudes, « Tu l'as oublie ? », bilan.
 * Bilan de l'annee : 7 ecrans mis en scene, ouvert tout seul a partir du 20 decembre (ou en janvier pour l'annee passee).
 * Icones : assets/stats/<nom>.png (assets/stats/generer-icones-stats.py) ; sons : assets/sfx/<nom>.wav. */

/* ====================================================================== donnees */

#define ST_FILE DATA_DIR "/stats/principal/vita.json"
#define ST_MAXS 6000
typedef struct {
  long long start; /* secondes depuis 1970 (UTC) */
  int dur;         /* secondes */
  char id[16];
} StSess;
static StSess st_s[ST_MAXS];
static int st_n, st_loaded, st_rev = 1;

static void st_load(void) {
  if (st_loaded) return;
  st_loaded = 1;
  st_n = 0;
  SceUID f = sceIoOpen(ST_FILE, SCE_O_RDONLY, 0);
  if (f < 0) return;
  SceOff sz = sceIoLseek(f, 0, SCE_SEEK_END);
  sceIoLseek(f, 0, SCE_SEEK_SET);
  char *b = sz > 0 && sz < (4 << 20) ? (char *)malloc((size_t)sz + 1) : NULL;
  if (!b || sceIoRead(f, b, (int)sz) != (int)sz) {
    free(b);
    sceIoClose(f);
    return;
  }
  sceIoClose(f);
  b[sz] = 0;
  char *p = strstr(b, "\"sessions\"");
  if (p) p = strchr(p, '[');
  if (p) {
    ++p;
    while (*p && st_n < ST_MAXS) {
      while (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r' || *p == '\t') ++p;
      if (*p != '[') break;
      ++p;
      long long s0 = strtoll(p, &p, 10);
      while (*p == ' ' || *p == ',') ++p;
      long long d0 = strtoll(p, &p, 10);
      char *e = strchr(p, ']');
      if (!e) break;
      char *q = strchr(p, '"');
      StSess *x = &st_s[st_n];
      x->id[0] = 0;
      if (q && q < e) {
        ++q;
        int k = 0;
        while (*q && *q != '"' && k < 15) x->id[k++] = *q++;
        x->id[k] = 0;
      }
      p = e + 1;
      if (s0 > 0 && d0 > 0 && x->id[0]) {
        x->start = s0 / 1000;
        x->dur = (int)(d0 / 1000);
        ++st_n;
      }
    }
  }
  free(b);
}

static void st_save(void) {
  sceIoMkdir(DATA_DIR "/stats", 0777);
  sceIoMkdir(DATA_DIR "/stats/principal", 0777);
  int cap = 96 + st_n * 72;
  char *b = (char *)malloc((size_t)cap);
  if (!b) return;
  int l = snprintf(b, cap, "{\"appareil\":\"vita\",\"sessions\":[");
  for (int i = 0; i < st_n && l < cap - 80; ++i)
    l += snprintf(b + l, cap - l, "%s[%lld,%lld,\"%s\",\"\"]", i ? "," : "", st_s[i].start * 1000LL,
                  (long long)st_s[i].dur * 1000LL, st_s[i].id);
  l += snprintf(b + l, cap - l, "]}\n");
  SceUID f = sceIoOpen(ST_FILE ".tmp", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (f >= 0) {
    int ok = sceIoWrite(f, b, l) == l;
    sceIoClose(f);
    if (ok) {
      sceIoRemove(ST_FILE);
      sceIoRename(ST_FILE ".tmp", ST_FILE);
    }
  }
  free(b);
}

/* Une partie terminee (session_end, au retour dans Area Play). */
static void st_add(long long start, long long d, const char *id) {
  st_load();
  if (st_n >= ST_MAXS) { /* plein : les plus anciennes partent */
    memmove(st_s, st_s + 500, (size_t)(st_n - 500) * sizeof(StSess));
    st_n -= 500;
  }
  StSess *x = &st_s[st_n++];
  x->start = start;
  x->dur = (int)d;
  snprintf(x->id, sizeof(x->id), "%s", id);
  st_save();
  ++st_rev;
}

/* ---- heure locale ---- */
static void st_tm(long long t, struct tm *out) {
  time_t tt = (time_t)(t + local_offset());
  gmtime_r(&tt, out);
}
static long long st_day(long long t) { return (t + local_offset()) / 86400; }
static int st_year(long long t) {
  struct tm m;
  st_tm(t, &m);
  return m.tm_year + 1900;
}
static int st_hour(long long t) {
  struct tm m;
  st_tm(t, &m);
  return m.tm_hour;
}
/* Couleurs des moments (haut, bas de la barre) : le bas d'une barre reprend le haut de la precedente.
 * Matin bleu nuit vers jaune, apres-midi jaune vers orange, soir orange vers mauve, nuit mauve vers bleu nuit ;
 * [2] : couleur du texte et de l'icone du moment prefere. */
static const unsigned MOMENT_COL[4][3] = {{C(0xFF, 0xE0, 0x8A, 255), C(0x3E, 0x62, 0xC8, 255), C(0xFF, 0xE0, 0x8A, 255)},
                                          {C(0xFF, 0x9A, 0x3C, 255), C(0xFF, 0xE9, 0x7A, 255), C(0xFF, 0xB0, 0x4D, 255)},
                                          {C(0xB0, 0x7C, 0xD8, 255), C(0xFF, 0x9A, 0x3C, 255), C(0xD9, 0xA0, 0xF0, 255)},
                                          {C(0x1E, 0x2A, 0x78, 255), C(0xB0, 0x7C, 0xD8, 255), C(0xA9, 0xA3, 0xFF, 255)}};
static int st_moment(int h) { return h >= 5 && h <= 11 ? 0 : h >= 12 && h <= 17 ? 1 : h >= 18 && h <= 22 ? 2 : 3; }

/* ---- jeu d'un identifiant (table de hachage refaite a chaque calcul) ---- */
#define ST_H 8192
static short st_hash[ST_H];
static unsigned st_hk(const char *s) {
  unsigned h = 2166136261u;
  for (; *s; ++s) h = (h ^ (unsigned char)*s) * 16777619u;
  return h & (ST_H - 1);
}
static void st_hash_build(void) {
  memset(st_hash, 0, sizeof(st_hash));
  for (int i = 0; i < app_n; ++i) {
    if (!all_apps[i].id[0]) continue;
    unsigned h = st_hk(all_apps[i].id);
    while (st_hash[h]) h = (h + 1) & (ST_H - 1);
    st_hash[h] = (short)(i + 1);
  }
}
static Game *st_game(const char *id) {
  for (unsigned h = st_hk(id); st_hash[h]; h = (h + 1) & (ST_H - 1))
    if (strcmp(all_apps[st_hash[h] - 1].id, id) == 0) return &all_apps[st_hash[h] - 1];
  return NULL;
}
static int st_is_game(const Game *g) { return g && g->kind != KIND_HB; }

/* Image de la console (celle de sa tuile dans Jeux), NULL si aucune. */
static vita2d_texture *st_sys_image(int kind) {
  for (int i = 0; i < n_systems; ++i) {
    int k = i == 0 ? KIND_VITA : i == 1 ? KIND_PSP : KIND_CUSTOM0 + sys_slot[i];
    if (k != kind) continue;
    if (!systems[i].icon) load_system_icon(&systems[i]);
    return systems[i].icon;
  }
  return NULL;
}
static const char *st_sys_name(int kind) {
  if (kind == KIND_VITA) return "PS Vita";
  if (kind == KIND_PSP) return "PSP";
  return kind_name(kind);
}

/* ---- textes ---- */
static void st_dur(long long sec, char *out, int n) {
  long long m = sec / 60;
  if (m < 1) snprintf(out, n, "%s", L("< 1 min"));
  else if (m < 60) snprintf(out, n, L("%d min"), (int)m);
  else if (m < 600 && m % 60) snprintf(out, n, L("%d h %02d"), (int)(m / 60), (int)(m % 60));
  else snprintf(out, n, L("%d h"), (int)(m / 60));
}
static void st_days_txt(int d, char *out, int n) {
  if (d == 1) snprintf(out, n, "%s", L("1 jour"));
  else snprintf(out, n, L("%d jours"), d);
}

/* ====================================================================== calculs */

typedef struct {
  long long total;
  int games, launches, streak, best, ndays;
  Game *top_g[5];
  long long top_t[5];
  int ntop;
  int sys_k[5];
  long long sys_t[5];
  int nsys;
  Game *forgot;
  int moment;
  long long mw[4];
  int fav_day; /* 0 dimanche .. 6 samedi, -1 inconnu */
  int systems;
  long long longest, longest_start;
  Game *longest_g;
  long long avg;
} StSum;
static StSum S;
static int S_rev = -1, S_apps = -1;

static int cmp_ll(const void *a, const void *b) {
  long long x = *(const long long *)a, y = *(const long long *)b;
  return x < y ? -1 : x > y;
}

static void st_sum(void) {
  st_load();
  if (S_rev == st_rev && S_apps == app_n) return;
  S_rev = st_rev;
  S_apps = app_n;
  st_hash_build();
  memset(&S, 0, sizeof(S));
  S.fav_day = -1;
  long long sys_tot[64];
  int sys_seen[64];
  memset(sys_tot, 0, sizeof(sys_tot));
  memset(sys_seen, 0, sizeof(sys_seen));
  long long *days = (long long *)malloc(sizeof(long long) * (size_t)(st_n + 2 * n_stats + 2));
  int nd = 0;
  long long now = (long long)time(NULL);
  long long fg_total = -1;
  for (int i = 0; i < n_stats; ++i) {
    Stat *st = &stats[i];
    Game *g = st_game(st->id);
    if (!st_is_game(g) || (!st->launches && !st->total)) continue;
    S.games++;
    S.total += st->total;
    S.launches += (int)st->launches;
    int k = g->kind & 63;
    if (!sys_seen[k]) S.systems++;
    sys_seen[k] = 1;
    sys_tot[k] += st->total;
    if (days) {
      if (g->last_played > 0) days[nd++] = st_day(g->last_played);
      if (st->first > 0) days[nd++] = st_day(st->first);
    }
    if (g->hidden) continue;
    if (st->total > 0) { /* classement des 5 premiers */
      int p = S.ntop < 5 ? S.ntop++ : 5;
      if (p == 5 && st->total <= S.top_t[4]) p = -1;
      if (p == 5) p = 4;
      if (p >= 0) {
        while (p > 0 && S.top_t[p - 1] < (long long)st->total) {
          S.top_g[p] = S.top_g[p - 1];
          S.top_t[p] = S.top_t[p - 1];
          --p;
        }
        S.top_g[p] = g;
        S.top_t[p] = st->total;
      }
    }
    /* un jeu aime (beaucoup de temps) mais pas lance depuis un mois */
    if (g->last_played > 0 && g->last_played < now - 30LL * 86400 && (long long)st->total > fg_total) {
      fg_total = st->total;
      S.forgot = g;
    }
  }
  for (int k = 0; k < 64; ++k) { /* 5 consoles les plus jouees */
    if (sys_tot[k] <= 0) continue;
    int p = S.nsys < 5 ? S.nsys++ : 5;
    if (p == 5 && sys_tot[k] <= S.sys_t[4]) continue;
    if (p == 5) p = 4;
    while (p > 0 && S.sys_t[p - 1] < sys_tot[k]) {
      S.sys_k[p] = S.sys_k[p - 1];
      S.sys_t[p] = S.sys_t[p - 1];
      --p;
    }
    S.sys_k[p] = k;
    S.sys_t[p] = sys_tot[k];
  }
  /* parties notees : moments, jour prefere, plus longue session, jours joues */
  long long wd[7] = {0};
  int any = 0;
  for (int i = 0; i < st_n; ++i) {
    StSess *x = &st_s[i];
    if (days) days[nd++] = st_day(x->start);
    if (!st_is_game(st_game(x->id))) continue;
    any = 1;
    S.mw[st_moment(st_hour(x->start))] += x->dur;
    struct tm m;
    st_tm(x->start, &m);
    wd[m.tm_wday] += x->dur;
    if (x->dur > S.longest) {
      S.longest = x->dur;
      S.longest_start = x->start;
      S.longest_g = st_game(x->id);
    }
  }
  if (!any) /* avant la 1.3 : heures des derniers lancements */
    for (int i = 0; i < app_n; ++i)
      if (st_is_game(&all_apps[i]) && all_apps[i].last_played > 0) S.mw[st_moment(st_hour(all_apps[i].last_played))]++;
  S.moment = -1;
  for (int k = 0; k < 4; ++k)
    if (S.mw[k] > 0 && (S.moment < 0 || S.mw[k] > S.mw[S.moment])) S.moment = k;
  for (int k = 0; k < 7; ++k)
    if (wd[k] > 0 && (S.fav_day < 0 || wd[k] > wd[S.fav_day])) S.fav_day = k;
  S.avg = S.launches > 0 ? S.total / S.launches : 0;
  if (days && nd > 0) { /* series de jours d'affilee */
    qsort(days, (size_t)nd, sizeof(long long), cmp_ll);
    int u = 1;
    for (int i = 1; i < nd; ++i)
      if (days[i] != days[u - 1]) days[u++] = days[i];
    nd = u;
    S.ndays = nd;
    int run = 0;
    for (int i = 0; i < nd; ++i) {
      run = i > 0 && days[i] == days[i - 1] + 1 ? run + 1 : 1;
      if (run > S.best) S.best = run;
    }
    long long today = st_day(now), d = days[nd - 1] == today ? today : today - 1;
    for (int i = nd - 1; i >= 0 && days[i] == d; --i, --d) S.streak++;
  }
  free(days);
}

/* ---- paliers de la page (6) : metal 0 bronze, 1 argent, 2 or ---- */
enum { SI_CADEAU = 0, SI_CALENDRIER, SI_CANAPE, SI_COEUR, SI_COUCHER, SI_DISQUE, SI_ECLAIR, SI_ETOILE, SI_FANTOME,
       SI_FLAMME, SI_GRILLE, SI_HIBOU, SI_HORLOGE, SI_JOUER, SI_LEVER, SI_LUNE, SI_MANETTE, SI_MEDAILLE, SI_PILE,
       SI_SABLIER, SI_SOLEIL, SI_TROPHEE, SI_N };
static const char *si_names[SI_N] = {"cadeau", "calendrier", "canape", "coeur", "coucher", "disque", "eclair", "etoile",
    "fantome", "flamme", "grille", "hibou", "horloge", "jouer", "lever", "lune", "manette", "medaille", "pile", "sablier",
    "soleil", "trophee"};

typedef struct {
  int icon, metal;
  float prog;
  char name[32], value[64], next[48];
} StBadge;
static StBadge st_badges[6];

static void st_badge(StBadge *b, int icon, const char *name, long long v, const int *t, int n) {
  int k = 0;
  while (k < n && v >= t[k]) ++k;
  b->icon = icon;
  b->metal = k == 0 ? -1 : k * 3 <= n ? 0 : k * 3 <= n * 2 ? 1 : 2;
  int prev = k > 0 ? t[k - 1] : 0;
  b->prog = k >= n ? 1.0f : (float)(v - prev) / (float)(t[k] - prev);
  if (b->prog < 0) b->prog = 0;
  if (b->prog > 1) b->prog = 1;
  snprintf(b->name, sizeof(b->name), "%s", L(name));
  b->next[0] = 0;
  if (k >= n) snprintf(b->next, sizeof(b->next), "%s", L("Tous les paliers atteints"));
}

static void st_badges_make(void) {
  static const int t_h[] = {1, 5, 10, 25, 50, 100, 250, 500, 1000}, t_fan[] = {1, 5, 10, 25, 50, 100},
                   t_col[] = {1, 5, 10, 25, 50, 100, 250, 500}, t_reg[] = {2, 3, 7, 14, 30, 60, 100, 365},
                   t_sys[] = {1, 2, 3, 5, 8, 12}, t_mar[] = {30, 60, 120, 180, 240, 360};
  char d[32];
  long long gh = S.ntop ? S.top_t[0] / 3600 : 0;
  StBadge *b = st_badges;
  st_badge(&b[0], SI_HORLOGE, "Passionné", S.total / 3600, t_h, 9);
  snprintf(b[0].value, sizeof(b[0].value), L("%d h de jeu"), (int)(S.total / 3600));
  st_badge(&b[1], SI_COEUR, "Fan absolu", gh, t_fan, 6);
  if (S.ntop && gh >= 1) snprintf(b[1].value, sizeof(b[1].value), L("%d h sur %s"), (int)gh, S.top_g[0]->title);
  else snprintf(b[1].value, sizeof(b[1].value), "%s", L("1 h sur un jeu"));
  st_badge(&b[2], SI_PILE, "Collectionneur", S.games, t_col, 8);
  snprintf(b[2].value, sizeof(b[2].value), L(S.games == 1 ? "%d jeu lancé" : "%d jeux lancés"), S.games);
  st_badge(&b[3], SI_FLAMME, "Régulier", S.best, t_reg, 8);
  snprintf(b[3].value, sizeof(b[3].value), L("%d jours d'affilée"), S.best);
  st_badge(&b[4], SI_DISQUE, "Rétro-voyageur", S.systems, t_sys, 6);
  if (S.systems == 1) snprintf(b[4].value, sizeof(b[4].value), "%s", L("1 console"));
  else snprintf(b[4].value, sizeof(b[4].value), L("%d consoles"), S.systems);
  st_badge(&b[5], SI_LUNE, "Marathonien", S.longest / 60, t_mar, 6);
  st_dur(S.longest, d, sizeof(d));
  snprintf(b[5].value, sizeof(b[5].value), L("Session de %s"), d);
  /* palier suivant */
  const int *ts[6] = {t_h, t_fan, t_col, t_reg, t_sys, t_mar};
  const int tn[6] = {9, 6, 8, 8, 6, 6};
  const long long vs[6] = {S.total / 3600, gh, S.games, S.best, S.systems, S.longest / 60};
  for (int i = 0; i < 6; ++i) {
    int k = 0;
    while (k < tn[i] && vs[i] >= ts[i][k]) ++k;
    if (k >= tn[i]) continue;
    int nx = ts[i][k];
    if (i == 0 || i == 1) snprintf(b[i].next, sizeof(b[i].next), L("Prochain : %d h"), nx);
    else if (i == 2) snprintf(b[i].next, sizeof(b[i].next), L("Prochain : %d jeux"), nx);
    else if (i == 3) snprintf(b[i].next, sizeof(b[i].next), L("Prochain : %d jours"), nx);
    else if (i == 4) snprintf(b[i].next, sizeof(b[i].next), L("Prochain : %d consoles"), nx);
    else {
      st_dur((long long)nx * 60, d, sizeof(d));
      snprintf(b[i].next, sizeof(b[i].next), L("Prochain : %s"), d);
    }
  }
}

/* ====================================================================== trophees */

/* Dernier palier : platine ; les autres en tiers (arrondis au-dessus) : bronze, argent, or. -1 : aucun. */
static int tr_metal_of(int k, int n) {
  if (k <= 0) return -1;
  if (k >= n) return 3;
  int m = n - 1;
  return k <= (m + 2) / 3 ? 0 : k <= (2 * m + 2) / 3 ? 1 : 2;
}

#define TR_N 16
#define TR_MAXT 9
typedef struct {
  int fam, icon, n, k;
  float prog;
  const char *name, *desc;
  char tiers[TR_MAXT][16];
  char next[72];
} Tro;
static Tro tr_list[TR_N];
static const char *tr_fams[5] = {"Tous", "Temps", "Collection", "Régularité", "Moments"};

static void tr_lbl(int v, int unit, char *out, int n) { /* unit : 0 nombre, 1 h, 2 min, 3 jours (age), 4 fetes */
  if (unit == 1) snprintf(out, n, "%d h", v);
  else if (unit == 2) {
    if (v < 60) snprintf(out, n, "%d min", v);
    else if (v % 60 == 0) snprintf(out, n, "%d h", v / 60);
    else snprintf(out, n, "%d h %02d", v / 60, v % 60);
  } else if (unit == 3) {
    if (v < 30) snprintf(out, n, L(v == 1 ? "1 jour" : "%d jours"), v);
    else if (v < 365) snprintf(out, n, L(v / 30 == 1 ? "1 mois" : "%d mois"), v / 30);
    else snprintf(out, n, L(v / 365 == 1 ? "1 an" : "%d ans"), v / 365);
  } else if (unit == 4) snprintf(out, n, L(v == 1 ? "1 fête" : "%d fêtes"), v);
  else snprintf(out, n, "%d", v);
}

static void tro(Tro *t, int fam, int icon, const char *name, const char *desc, long long v, const int *th, int n, int unit,
                const char *now) {
  t->fam = fam;
  t->icon = icon;
  t->name = name;
  t->desc = desc;
  t->n = n;
  int k = 0;
  while (k < n && v >= th[k]) ++k;
  t->k = k;
  int prev = k > 0 ? th[k - 1] : 0;
  t->prog = k >= n ? 1.0f : (float)(v - prev) / (float)(th[k] - prev);
  if (t->prog < 0) t->prog = 0;
  for (int j = 0; j < n && j < TR_MAXT; ++j) tr_lbl(th[j], unit, t->tiers[j], sizeof(t->tiers[j]));
  if (k >= n) snprintf(t->next, sizeof(t->next), "%s", L("Tous les paliers atteints"));
  else {
    char nx[24], p[40];
    tr_lbl(th[k], unit, nx, sizeof(nx));
    snprintf(p, sizeof(p), L("prochain : %s"), nx);
    if (now && now[0]) snprintf(t->next, sizeof(t->next), "%s · %s", now, p);
    else snprintf(t->next, sizeof(t->next), "%s", p);
  }
}

static void tr_easter(int y, int *mo, int *da) {
  int a = y % 19, b = y / 100, c = y % 100, d = b / 4, e = b % 4, f = (b + 8) / 25, g = (b - f + 1) / 3;
  int h = (19 * a + b - d - g + 15) % 30, i = c / 4, k = c % 4, l = (32 + 2 * e + 2 * i - h - k) % 7;
  int m = (a + 11 * h + 22 * l) / 451;
  *mo = (h + l - 7 * m + 114) / 31;
  *da = (h + l - 7 * m + 114) % 31 + 1;
}

static int tr_rev = -1;
static void tr_make(void) {
  st_sum();
  if (tr_rev == S_rev) return;
  tr_rev = S_rev;
  /* parties dans l'ordre (le fichier l'est deja) : temps par jour, nuits, matins, week-end, fetes, jeux retrouves */
  long long best_day = 0, cur_day = -1, cur_t = 0, weekend = 0;
  int night = 0, early = 0, archeo = 0, nfete = 0;
  int fetes[64];
  for (int i = 0; i < st_n; ++i) {
    StSess *x = &st_s[i];
    long long d = st_day(x->start);
    if (d != cur_day) {
      cur_day = d;
      cur_t = 0;
    }
    cur_t += x->dur;
    if (cur_t > best_day) best_day = cur_t;
    struct tm m;
    st_tm(x->start, &m);
    if (m.tm_hour < 5) ++night;
    else if (m.tm_hour < 8) ++early;
    if (m.tm_wday == 0 || m.tm_wday == 6) weekend += x->dur;
    int mo = m.tm_mon + 1, da = m.tm_mday, em, ed, kind = -1;
    tr_easter(m.tm_year + 1900, &em, &ed);
    if (mo == 12 && da == 25) kind = 0;
    else if (mo == 1 && da == 1) kind = 1;
    else if (mo == 10 && da == 31) kind = 2;
    else if (mo == em && da == ed) kind = 3;
    if (kind >= 0) {
      int key = (m.tm_year + 1900) * 4 + kind, seen = 0;
      for (int j = 0; j < nfete; ++j) seen |= fetes[j] == key;
      if (!seen && nfete < 64) fetes[nfete++] = key;
    }
    for (int j = i - 1; j >= 0; --j) /* partie precedente du meme jeu */
      if (strcmp(st_s[j].id, x->id) == 0) {
        if (x->start - st_s[j].start >= 182LL * 86400) ++archeo;
        break;
      }
  }
  int hour_games = 0;
  long long first = 0;
  for (int i = 0; i < n_stats; ++i) {
    Game *g = st_game(stats[i].id);
    if (!st_is_game(g)) continue;
    if (stats[i].total >= 3600) ++hour_games;
    if (stats[i].first > 0 && (!first || stats[i].first < first)) first = stats[i].first;
  }
  if (st_n > 0 && (!first || st_s[0].start < first)) first = st_s[0].start;
  long long since = first ? ((long long)time(NULL) - first) / 86400 : 0;
  char a[48], b[48];
  static const int t_h[] = {1, 5, 10, 25, 50, 100, 250, 500, 1000}, t_fan[] = {1, 5, 10, 25, 50, 100},
                   t_mar[] = {30, 60, 120, 180, 240, 360}, t_jour[] = {120, 240, 360, 480, 600, 720},
                   t_col[] = {1, 5, 10, 25, 50, 100, 250, 500}, t_sys[] = {1, 2, 3, 5, 8, 12},
                   t_cons[] = {5, 10, 25, 50, 100, 250, 500}, t_tat[] = {3, 10, 25, 50, 100},
                   t_reg[] = {2, 3, 7, 14, 30, 60, 100, 365}, t_fid[] = {10, 50, 100, 250, 500, 1000},
                   t_nuit[] = {1, 10, 50, 100, 250}, t_we[] = {5, 25, 100, 250, 500}, t_arc[] = {1, 5, 10, 25},
                   t_vet[] = {30, 182, 365, 730, 1825}, t_fete[] = {1, 3, 5, 10};
  Tro *t = tr_list;
  st_dur(S.total, a, sizeof(a));
  tro(&t[0], 1, SI_HORLOGE, "Passionné", "Temps de jeu au total", S.total / 3600, t_h, 9, 1, a);
  a[0] = 0;
  if (S.ntop) {
    st_dur(S.top_t[0], b, sizeof(b));
    snprintf(a, sizeof(a), "%.24s : %s", S.top_g[0]->title, b);
  }
  tro(&t[1], 1, SI_COEUR, "Fan absolu", "Temps sur un seul jeu", S.ntop ? S.top_t[0] / 3600 : 0, t_fan, 6, 1, a);
  a[0] = 0;
  if (S.longest > 0) {
    st_dur(S.longest, b, sizeof(b));
    snprintf(a, sizeof(a), L("record %s"), b);
  }
  tro(&t[2], 1, SI_LUNE, "Marathonien", "Plus longue session", S.longest / 60, t_mar, 6, 2, a);
  a[0] = 0;
  if (best_day > 0) {
    st_dur(best_day, b, sizeof(b));
    snprintf(a, sizeof(a), L("record %s"), b);
  }
  tro(&t[3], 1, SI_ECLAIR, "Journée de folie", "Temps joué en une seule journée", best_day / 60, t_jour, 6, 2, a);
  snprintf(a, sizeof(a), L("%d jeux"), S.games);
  tro(&t[4], 2, SI_PILE, "Collectionneur", "Jeux lancés", S.games, t_col, 8, 0, a);
  snprintf(a, sizeof(a), L("%d consoles"), S.systems);
  tro(&t[5], 2, SI_DISQUE, "Rétro-voyageur", "Consoles jouées", S.systems, t_sys, 6, 0, a);
  a[0] = 0;
  if (S.nsys) {
    st_dur(S.sys_t[0], b, sizeof(b));
    snprintf(a, sizeof(a), "%s : %s", L(st_sys_name(S.sys_k[0])), b);
  }
  tro(&t[6], 2, SI_MANETTE, "Fan de console", "Temps sur une seule console", S.nsys ? S.sys_t[0] / 3600 : 0, t_cons, 7, 1, a);
  snprintf(a, sizeof(a), L("%d jeux"), hour_games);
  tro(&t[7], 2, SI_GRILLE, "Touche-à-tout", "Jeux joués plus d'une heure", hour_games, t_tat, 5, 0, a);
  snprintf(b, sizeof(b), L("%d jours"), S.best);
  snprintf(a, sizeof(a), L("record %s"), b);
  tro(&t[8], 3, SI_FLAMME, "Régulier", "Jours d'affilée", S.best, t_reg, 8, 0, a);
  snprintf(a, sizeof(a), L("%d jours"), S.ndays);
  tro(&t[9], 3, SI_CALENDRIER, "Fidèle", "Jours de jeu au total", S.ndays, t_fid, 6, 0, a);
  snprintf(a, sizeof(a), L("%d parties"), night);
  tro(&t[10], 3, SI_HIBOU, "Noctambule", "Parties lancées entre minuit et 5 h", night, t_nuit, 5, 0, a);
  snprintf(a, sizeof(a), L("%d parties"), early);
  tro(&t[11], 3, SI_LEVER, "Lève-tôt", "Parties lancées entre 5 h et 8 h", early, t_nuit, 5, 0, a);
  st_dur(weekend, a, sizeof(a));
  tro(&t[12], 3, SI_CANAPE, "Week-end", "Temps de jeu le week-end", weekend / 3600, t_we, 5, 1, a);
  snprintf(a, sizeof(a), L("%d jeux retrouvés"), archeo);
  tro(&t[13], 4, SI_FANTOME, "Archéologue", "Relancer un jeu oublié depuis 6 mois", archeo, t_arc, 4, 0, a);
  a[0] = 0;
  if (since > 0) tr_lbl((int)since, 3, a, sizeof(a));
  tro(&t[14], 4, SI_SABLIER, "Vétéran", "Ancienneté (depuis la première partie)", since, t_vet, 5, 3, a);
  tr_lbl(nfete, 4, a, sizeof(a));
  tro(&t[15], 4, SI_CADEAU, "Jour de fête", "Jouer à Noël, au Nouvel An, à Pâques ou à Halloween", nfete, t_fete, 4, 4, a);
}

/* ====================================================================== bilan de l'annee : calculs */

typedef struct {
  int y, games, launches, ntop, sys_k;
  long long total, sys_t, longest, longest_start;
  Game *top_g[5];
  long long top_t[5];
  Game *longest_g;
} StYear;
static StYear Y;

static void st_year_sum(int y) {
  st_sum();
  memset(&Y, 0, sizeof(Y));
  Y.y = y;
  Y.sys_k = -1;
  static long long per[MAX_TOTAL];
  static unsigned char first_in[MAX_TOTAL];
  memset(per, 0, sizeof(per));
  memset(first_in, 0, sizeof(first_in));
  /* jeu decouvert cette annee : tout son temps compte ; sinon, les parties notees de l'annee */
  for (int i = 0; i < n_stats; ++i) {
    Game *g = st_game(stats[i].id);
    if (!st_is_game(g) || !stats[i].first || st_year(stats[i].first) != y) continue;
    int gi = (int)(g - all_apps);
    first_in[gi] = 1;
    per[gi] = stats[i].total;
    Y.launches += (int)stats[i].launches;
  }
  for (int i = 0; i < st_n; ++i) {
    StSess *x = &st_s[i];
    if (st_year(x->start) != y) continue;
    Game *g = st_game(x->id);
    if (!st_is_game(g)) continue;
    int gi = (int)(g - all_apps);
    if (!first_in[gi]) {
      per[gi] += x->dur;
      Y.launches++;
    }
    if (x->dur > Y.longest) {
      Y.longest = x->dur;
      Y.longest_start = x->start;
      Y.longest_g = g;
    }
  }
  long long sys_tot[64];
  memset(sys_tot, 0, sizeof(sys_tot));
  for (int i = 0; i < app_n; ++i) {
    Game *g = &all_apps[i];
    if (!st_is_game(g)) continue;
    if (per[i] > 0 || first_in[i]) Y.games++;
    else if (g->last_played > 0 && st_year(g->last_played) == y) Y.games++;
    if (per[i] <= 0) continue;
    Y.total += per[i];
    sys_tot[g->kind & 63] += per[i];
    int p = Y.ntop < 5 ? Y.ntop++ : 5;
    if (p == 5 && per[i] <= Y.top_t[4]) continue;
    if (p == 5) p = 4;
    while (p > 0 && Y.top_t[p - 1] < per[i]) {
      Y.top_g[p] = Y.top_g[p - 1];
      Y.top_t[p] = Y.top_t[p - 1];
      --p;
    }
    Y.top_g[p] = g;
    Y.top_t[p] = per[i];
  }
  for (int k = 0; k < 64; ++k)
    if (sys_tot[k] > 0 && (Y.sys_k < 0 || sys_tot[k] > Y.sys_t)) {
      Y.sys_k = k;
      Y.sys_t = sys_tot[k];
    }
}

/* ====================================================================== dessin : outils */

static const unsigned int METAL[4][3] = {
    {C(0xFF, 0xD2, 0xA6, 255), C(0xD9, 0x89, 0x4A, 255), C(0x8A, 0x4A, 0x1C, 255)},
    {C(0xFF, 0xFF, 0xFF, 255), C(0xC9, 0xD3, 0xDF, 255), C(0x7D, 0x88, 0x98, 255)},
    {C(0xFF, 0xF1, 0xA8, 255), C(0xF2, 0xC9, 0x4C, 255), C(0xB0, 0x7D, 0x12, 255)},
    {C(0xF0, 0xF4, 0xFF, 255), C(0xA9, 0xBC, 0xE8, 255), C(0x4F, 0x5F, 0x94, 255)}};
static const unsigned int METAL_TEXT[4] = {C(0x4A, 0x22, 0x08, 255), C(0x3A, 0x43, 0x50, 255), C(0x5A, 0x3D, 0x00, 255),
                                           C(0x1C, 0x26, 0x50, 255)};
static const unsigned int METAL_ICON[4] = {C(0xF0, 0xA8, 0x68, 255), C(0xE8, 0xEE, 0xF6, 255), C(0xFF, 0xD7, 0x5E, 255),
                                           C(0xDD, 0xE6, 0xFF, 255)};
#define ST_GOLD C(0xFF, 0xD7, 0x5E, 255)
#define ST_WHITE C(255, 255, 255, 255)
static const char *metal_name(int m) { return m == 3 ? "Platine" : m == 2 ? "Or" : m == 1 ? "Argent" : "Bronze"; }

static float st_eo(float x) {
  x = x < 0 ? 0 : x > 1 ? 1 : x;
  float u = 1 - x;
  return 1 - u * u * u;
}
static float st_eb(float x) {
  x = x < 0 ? 0 : x > 1 ? 1 : x;
  float t = x - 1;
  return 1 + 2.70158f * t * t * t + 1.70158f * t * t;
}
static float st_seg(float v, float a, float b) {
  float t = (v - a) / (b - a);
  return t < 0 ? 0 : t > 1 ? 1 : t;
}

/* Rectangle arrondi en degrade (diagonal si diag, sinon vertical) : 3 couleurs, ou 2 si c2 == 0. */
static void rr_grad(float x, float y, float w, float h, float r, unsigned c0, unsigned c1, unsigned c2, int diag, float a) {
  if (w <= 0 || h <= 0 || a <= 0.01f) return;
  float px[RR_MAXP], py[RR_MAXP];
  int n = rr_path(x, y, w, h, r, rr_seg(r), px, py);
  vita2d_color_vertex *v = vtx_alloc(n + 2);
  if (!v) return;
  unsigned mid = c2 ? c1 : mix(c0, c1, 0.5f);
  vtx_set(&v[0], x + w / 2, y + h / 2, fade(mid, a));
  for (int i = 0; i <= n; ++i) {
    float qx = px[i % n], qy = py[i % n];
    float t = diag ? ((qx - x) + (qy - y)) / (w + h) : (qy - y) / h;
    unsigned c = !c2 ? mix(c0, c1, t) : t < 0.5f ? mix(c0, c1, t * 2) : mix(c1, c2, (t - 0.5f) * 2);
    vtx_set(&v[i + 1], qx, qy, fade(c, a));
  }
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_FAN, v, n + 2);
}
static void metal_rr(float x, float y, float w, float h, float r, int m, float a) {
  if (m < 0) rr_grad(x, y, w, h, r, C(0x4B, 0x56, 0x68, 255), C(0x2A, 0x32, 0x41, 255), 0, 1, a);
  else rr_grad(x, y, w, h, r, METAL[m][0], METAL[m][1], METAL[m][2], 1, a);
}
static void disc(float cx, float cy, float r, unsigned c) { round_rect(cx - r, cy - r, 2 * r, 2 * r, r, c); }

/* Quadrilatere tourne (confettis, feuilles de laurier). */
static void quad_rot(float cx, float cy, float w, float h, float ang, unsigned c) {
  vita2d_color_vertex *v = vtx_alloc(4);
  if (!v) return;
  float co = cosf(ang), si = sinf(ang), hw = w / 2, hh = h / 2;
  static const float sx[4] = {-1, 1, -1, 1}, sy[4] = {-1, -1, 1, 1};
  for (int i = 0; i < 4; ++i) {
    float lx = sx[i] * hw, ly = sy[i] * hh;
    vtx_set(&v[i], cx + lx * co - ly * si, cy + lx * si + ly * co, c);
  }
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, 4);
}
/* Ellipse tournee (feuilles). */
static void oval_rot(float cx, float cy, float rx, float ry, float ang, unsigned c) {
  enum { N = 18 };
  vita2d_color_vertex *v = vtx_alloc(N + 2);
  if (!v) return;
  float co = cosf(ang), si = sinf(ang);
  vtx_set(&v[0], cx, cy, c);
  for (int i = 0; i <= N; ++i) {
    float a = 6.2831853f * i / N, lx = cosf(a) * rx, ly = sinf(a) * ry;
    vtx_set(&v[i + 1], cx + lx * co - ly * si, cy + lx * si + ly * co, c);
  }
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_FAN, v, N + 2);
}

/* ---- icones (assets/stats) ---- */
static vita2d_texture *si_tex[SI_N];
static int si_tried[SI_N];
static void si_draw(int id, float cx, float cy, float s, unsigned c) {
  if (id < 0 || id >= SI_N) return;
  if (!si_tried[id]) {
    char p[80];
    snprintf(p, sizeof(p), "app0:assets/stats/%s.png", si_names[id]);
    si_tex[id] = vita2d_load_PNG_file(p);
    si_tried[id] = 1;
  }
  if (si_tex[id])
    vita2d_draw_texture_tint_scale(si_tex[id], cx - s / 2, cy - s / 2, s / vita2d_texture_get_width(si_tex[id]),
                                   s / vita2d_texture_get_height(si_tex[id]), c);
}

/* Petit histogramme (icone du menu Stats). */
static void draw_stats_icon(float cx, float cy, unsigned c) {
  static const float bx[3] = {2, 8, 14}, bh[3] = {8, 14, 5};
  float x0 = cx - 10, base = cy + 8;
  for (int i = 0; i < 3; ++i) round_rect(x0 + bx[i], base - bh[i], 4, bh[i], 1.2f, c);
  fill_rect(x0, base + 0.5f, 20, 1.4f, c);
}

/* ---- textes : alignement 0 gauche, 1 centre, 2 droite ; maxw > 0 : coupe avec "..." ----
 * Tailles ramenees a celles des polices chargees (15, 17, 22, 30, 42) : une police utilisee a une autre taille
 * remplit son cache de lettres (texte flou, et l'ecran qui se fige quand le cache deborde). */
static int st_fs(int size) { return size <= 15 ? 15 : size <= 19 ? FS_BODY : size <= 25 ? FS_SECTION : size <= 35 ? FS_TITLE : FS_HERO; }
static void st_text(int style, float x, float y, int size, unsigned col, const char *s, int align, int maxw) {
  char b[192];
  size = st_fs(size);
  if (maxw > 0) fit_text(style, size, s, maxw, b, sizeof(b));
  else snprintf(b, sizeof(b), "%s", L(s));
  int w = text_w(style, size, b);
  draw_text(style, (int)(x - (align == 1 ? w / 2 : align == 2 ? w : 0)), (int)y, size, col, b);
}
/* Grands chiffres (bilan) : une police a part, pour ne pas remplir la reserve des polices de l'interface. */
static vita2d_font *st_big;
static int st_big_tried;
static void st_text_big(float x, float y, int size, unsigned col, const char *s, int align, int maxw) {
  s = L(s);
#if USE_TTF
  if (!st_big_tried) {
    st_big_tried = 1;
    st_big = vita2d_load_font_file(FONT_BOLD);
  }
  if (st_big && !has_cjk(s)) {
    int w = vita2d_font_text_width(st_big, (unsigned)size, s);
    while (maxw > 0 && w > maxw && size > 20) { /* trop large : plus petit */
      size -= 4;
      w = vita2d_font_text_width(st_big, (unsigned)size, s);
    }
    vita2d_font_draw_text(st_big, (int)(x - (align == 1 ? w / 2 : align == 2 ? w : 0)), (int)y, col, (unsigned)size, s);
    return;
  }
#endif
  st_text(ST_SEMI, x, y, size > FS_HERO ? FS_HERO : size, col, s, align, maxw);
}

/* Largeur d'un texte en grands chiffres (meme police que st_text_big, sans la reduction maxw). */
static int st_big_w(int size, const char *s) {
  s = L(s);
#if USE_TTF
  if (!st_big_tried) {
    st_big_tried = 1;
    st_big = vita2d_load_font_file(FONT_BOLD);
  }
  if (st_big && !has_cjk(s)) return vita2d_font_text_width(st_big, (unsigned)size, s);
#endif
  return text_w(ST_SEMI, size > FS_HERO ? FS_HERO : size, s);
}

/* ====================================================================== page Mes stats */

static int st_sel;
static float st_scroll, st_scroll_vis;
static float st_reveal[6]; /* temps depuis l'arrivee a l'ecran de chaque section (-1 : pas encore) */
static int st_sounds_done[6];
static int tr_open, tr_fam, tr_sel, tr_sheet;
static float tr_scroll, tr_scroll_vis;
static int rc_open, rc_page;
static void rc_show(int y);

static int st_sections(int *out) {
  int n = 0;
  out[n++] = 0;
  out[n++] = 1;
  out[n++] = 2;
  out[n++] = 3;
  if (S.forgot) out[n++] = 4;
  out[n++] = 5;
  return n;
}
#define ST_HEAD 30.0f
static float st_h(int sec) {
  static const float h[6] = {84, 240, 172, 176, 116, 74};
  return ST_HEAD + h[sec];
}

static void st_reset(void) {
  st_sel = 0;
  st_scroll = st_scroll_vis = 0;
  tr_open = 0;
  for (int i = 0; i < 6; ++i) {
    st_reveal[i] = -1;
    st_sounds_done[i] = 0;
  }
}

/* La section choisie reste visible. */
static void st_ensure(void) {
  int secs[6], n = st_sections(secs);
  float y = 92;
  for (int i = 0; i < n; ++i) {
    float h = st_h(secs[i]);
    if (i == st_sel) {
      if (y - st_scroll < BAR_H + 12) st_scroll = y - BAR_H - 12;
      if (y + h - st_scroll > FOOTER_Y - 12) st_scroll = y + h - (FOOTER_Y - 12);
      break;
    }
    y += h + 12;
  }
  if (st_sel == 0 || st_scroll < 0) st_scroll = 0;
}

static void tr_show(void) {
  tr_open = 1;
  tr_fam = tr_sel = tr_sheet = 0;
  tr_scroll = tr_scroll_vis = 0;
}

static void st_action(int sec) {
  if (sec == 2) tr_show();
  else if (sec == 4 && S.forgot) try_launch(S.forgot);
  else if (sec == 5) {
    struct tm m;
    st_tm((long long)time(NULL), &m);
    rc_show(m.tm_year + 1900);
  }
}

static int tr_shown(int *idx);
static void tr_input(int up, int down, int left, int right, int lt, int rt, int cross, int circle);

/* Touches de la page (retour 1 : le menu de gauche reprend la main). */
static int st_input(int up, int down, int left, int right, int lt, int rt, int cross, int circle) {
  if (tr_open) {
    tr_input(up, down, left, right, lt, rt, cross, circle);
    return 0;
  }
  int secs[6], n = st_sections(secs);
  if (up && st_sel > 0) {
    --st_sel;
    st_ensure();
  }
  if (down && st_sel < n - 1) {
    ++st_sel;
    st_ensure();
  }
  if (cross) st_action(secs[st_sel < n ? st_sel : 0]);
  return left || circle;
}

static void st_card(float x, float y, float w, float h, int f, float pa) {
  if (f) glow(x, y, w, h, 14, 1.0f, pa);
  round_rect(x, y, w, h, 14, fade(f ? T.sel_fill : with_alpha(T.card, 225), pa));
  round_outline(x, y, w, h, 14, fade(f ? T.acc : T.card_border, pa));
}

static void st_section_title(int sec, float x, float y, float pa) {
  static const int ic[6] = {SI_ETOILE, SI_TROPHEE, SI_MEDAILLE, SI_CALENDRIER, SI_FANTOME, SI_CADEAU};
  static const char *tt[6] = {"RÉSUMÉ", "CLASSEMENTS", "PALIERS", "HABITUDES", "TU L'AS OUBLIÉ ?", "BILAN"};
  si_draw(ic[sec], x + 8, y + 12, 16, fade(T.acc, pa));
  spaced(ST_REG, (int)x + 24, (int)y + 18, 15, fade(T.muted, pa), tt[sec], SPACING, 1);
}

static void tr_draw(float pa);

static void draw_stats(float pa) {
  st_sum();
  st_badges_make(); /* page sans sons : seuls ceux du bilan restent */
  sfx_prepare();    /* sons du bilan lus en arriere-plan, prets quand on l'ouvre */
  if (tr_open) {
    tr_draw(pa);
    return;
  }
  float dt = 1.0f / 60.0f;
  st_scroll_vis += (st_scroll - st_scroll_vis) * 0.2f;
  int secs[6], n = st_sections(secs);
  if (st_sel >= n) st_sel = n - 1;
  float x = CONTENT_X + g_ox, w = CONTENT_R - CONTENT_X, sc = st_scroll_vis;
  int focus = g_zone == ZONE_CONTENT;
  vita2d_set_clip_rectangle(0, BAR_H, SCREEN_W, FOOTER_Y);
  vita2d_enable_clipping();
  st_text(ST_SEMI, x, 78 - sc, FS_SECTION, fade(T.text, pa), "Mes stats", 0, 0);
  float y0 = 92;
  char b[96], b2[96];
  for (int i = 0; i < n; ++i) {
    int sec = secs[i];
    float y = y0 - sc, hh = st_h(sec);
    y0 += hh + 12;
    if (y > FOOTER_Y || y + hh < BAR_H) continue;
    int f = focus && i == st_sel;
    /* chaque section s'anime la premiere fois qu'elle arrive a l'ecran */
    if (st_reveal[sec] < 0 && y + hh > BAR_H + 20 && y < FOOTER_Y - 30) st_reveal[sec] = 0;
    float rv = st_reveal[sec] < 0 ? 0 : st_reveal[sec] / 1.5f;
    if (st_reveal[sec] >= 0) st_reveal[sec] += dt;
    if (rv > 1) rv = 1;
    float cy = y + ST_HEAD;
    st_section_title(sec, x, y, pa);
    if (sec == 0) { /* resume : 4 tuiles avec icone et compteur */
      float tw = (w - 30) / 4, e = st_eo(st_seg(rv, 0, 0.6f));
      static const unsigned tc[4] = {C(0x2F, 0x8C, 0xFF, 255), C(0x8B, 0x5C, 0xF6, 255), C(0xF9, 0x73, 0x16, 255),
                                     C(0x10, 0xB9, 0x81, 255)};
      static const int ti[4] = {SI_HORLOGE, SI_MANETTE, SI_FLAMME, SI_JOUER};
      for (int k = 0; k < 4; ++k) {
        float tx = x + k * (tw + 10);
        st_card(tx, cy, tw, 84, f, pa);
        round_rect(tx + 12, cy + 22, 40, 40, 11, fade(with_alpha(tc[k], 40), pa));
        si_draw(ti[k], tx + 32, cy + 42, 22, fade(tc[k], pa));
        if (k == 0) {
          st_dur((long long)(S.total * e), b, sizeof(b));
          snprintf(b2, sizeof(b2), "%s", L("Temps de jeu"));
        } else if (k == 1) {
          snprintf(b, sizeof(b), "%d", (int)(S.games * e + 0.5f));
          snprintf(b2, sizeof(b2), "%s", L("Jeux lancés"));
        } else if (k == 2) {
          st_days_txt((int)(S.streak * e + 0.5f), b, sizeof(b));
          snprintf(b2, sizeof(b2), L("Série · record %d"), S.best);
        } else {
          snprintf(b, sizeof(b), "%d", (int)(S.launches * e + 0.5f));
          if (S.avg > 0) {
            char d[24];
            st_dur(S.avg, d, sizeof(d));
            snprintf(b2, sizeof(b2), L("Parties · %s en moy."), d);
          } else snprintf(b2, sizeof(b2), "%s", L("Parties"));
        }
        st_text(ST_SEMI, tx + 62, cy + 44, FS_SECTION, fade(T.text, pa), b, 0, (int)tw - 70);
        st_text(ST_REG, tx + 62, cy + 66, 14, fade(T.muted, pa), b2, 0, (int)tw - 70);
      }
    } else if (sec == 1) { /* classements : podium des jeux, anneau des consoles */
      float lw = w * 0.56f, rw = w - lw - 10;
      st_card(x, cy, lw, 240, f, pa);
      if (!S.ntop) st_text(ST_REG, x + lw / 2, cy + 124, FS_BODY, fade(T.text_soft, pa), "Aucune partie pour l'instant", 1, 0);
      float base = cy + 176, pcx = x + lw / 2;
      static const float step_h[3] = {66, 50, 40};
      static vita2d_texture *mini[3];
      static int mini_tried;
      if (!mini_tried) { /* memes marches que le bilan : assets/stats/podium_mini_1..3.png (104 x hauteur) */
        mini_tried = 1;
        for (int i = 0; i < 3; ++i) {
          char pth[64];
          snprintf(pth, sizeof(pth), "app0:assets/stats/podium_mini_%d.png", i + 1);
          mini[i] = vita2d_load_PNG_file(pth);
        }
      }
      for (int k = 0; k < 3 && k < S.ntop; ++k) {
        float ccx = pcx + (k == 1 ? -128 : k == 2 ? 128 : 0);
        int order = k == 2 ? 0 : k == 1 ? 1 : 2, m = 2 - k;
        float full = step_h[k], h = full * st_eo(st_seg(rv, 0.05f + 0.08f * order, 0.45f + 0.08f * order));
        if (h > 1 && mini[k]) { /* image qui sort du bas */
          float iw = vita2d_texture_get_width(mini[k]), ih = vita2d_texture_get_height(mini[k]);
          vita2d_set_clip_rectangle((int)(ccx - 52), (int)(base - h), (int)(ccx + 52), (int)base + 1);
          vita2d_draw_texture_tint_scale(mini[k], ccx - 52, base - full, 104 / iw, full / ih, fade(C(255, 255, 255, 255), pa));
          vita2d_set_clip_rectangle(0, BAR_H, SCREEN_W, FOOTER_Y);
        } else if (h > 1) {
          metal_rr(ccx - 52, base - h, 104, h, 8, m, pa);
          if (rv >= 1) { /* reflet qui passe */
            float ph = fmodf(g_time / 2.6f, 1.0f), bx = ccx - 52 + (ph * 2.4f - 0.7f) * 104;
            vita2d_set_clip_rectangle((int)(ccx - 52), (int)(base - h), (int)(ccx + 52), (int)base);
            grad2(bx - 30, base - h, 30, h, C(255, 255, 255, 0), fade(C(255, 255, 255, 110), pa), 1);
            grad2(bx, base - h, 30, h, fade(C(255, 255, 255, 110), pa), C(255, 255, 255, 0), 1);
            vita2d_set_clip_rectangle(0, BAR_H, SCREEN_W, FOOTER_Y);
          }
          if (h > 30) {
            metal_rr(ccx - 15, base - h / 2 - 15, 30, 30, 15, m, pa);
            round_outline_t(ccx - 15, base - h / 2 - 15, 30, 30, 15, 1.5f, fade(C(255, 255, 255, 150), pa));
            snprintf(b, sizeof(b), "%d", k + 1);
            st_text(ST_SEMI, ccx, base - h / 2 + 6, 16, fade(METAL_TEXT[m], pa), b, 1, 0);
          }
        }
        float ce = st_eb(st_seg(rv, 0.25f + 0.1f * order, 0.6f + 0.1f * order)), ca = ce * 2 > 1 ? 1 : ce * 2;
        float cs = k == 0 ? 64 : 54, dy = (1 - ce) * 30;
        if (ca > 0.01f) {
          draw_thumb(S.top_g[k], ccx, base - full - 40 - cs + dy, cs + 20, cs, pa * ca);
          st_text(ST_SEMI, ccx, base - full - 22 + dy, 14, fade(T.text, pa * ca), S.top_g[k]->title, 1, 112);
          st_dur(S.top_t[k], b, sizeof(b));
          st_text(ST_REG, ccx, base - full - 6 + dy, 13, fade(T.muted, pa * ca), b, 1, 0);
        }
      }
      long long tmax = S.ntop ? S.top_t[0] : 1;
      for (int k = 3; k < 5 && k < S.ntop; ++k) {
        float ry = cy + 202 + (k - 3) * 24;
        round_rect(x + 14, ry - 15, 20, 20, 10, fade(with_alpha(T.acc, 46), pa));
        snprintf(b, sizeof(b), "%d", k + 1);
        st_text(ST_SEMI, x + 24, ry, 12, fade(T.text_soft, pa), b, 1, 0);
        st_text(ST_REG, x + 42, ry, 14, fade(T.text, pa), S.top_g[k]->title, 0, 150);
        float bw = lw - 42 - 160 - 60;
        round_rect(x + 200, ry - 9, bw, 7, 3.5f, fade(C(255, 255, 255, 20), pa));
        float pw = bw * (float)S.top_t[k] / (float)tmax * st_eo(st_seg(rv, 0.4f, 1));
        round_rect(x + 200, ry - 9, pw < 4 ? 4 : pw, 7, 3.5f, fade(T.acc, pa));
        st_dur(S.top_t[k], b, sizeof(b));
        st_text(ST_REG, x + lw - 14, ry, 13, fade(T.muted, pa), b, 2, 0);
      }
      /* consoles */
      float rx = x + lw + 10;
      st_card(rx, cy, rw, 240, f, pa);
      st_text(ST_SEMI, rx + 14, cy + 28, FS_BODY, fade(T.text, pa), "Consoles les plus jouées", 0, (int)rw - 28);
      long long tot = 0;
      for (int j = 0; j < S.nsys; ++j) tot += S.sys_t[j];
      if (tot < 1) tot = 1;
      static const unsigned cols[5] = {C(0x2F, 0x8C, 0xFF, 255), C(0x8B, 0x5C, 0xF6, 255), C(0x10, 0xB9, 0x81, 255),
                                       C(0xF5, 0x9E, 0x0B, 255), C(0x64, 0x74, 0x8B, 255)};
      float ring = st_eo(st_seg(rv, 0.05f, 0.8f)), rcx = rx + 72, rcy = cy + 112, rr = 56;
      draw_ring(rcx, rcy, rr, 16, fade(C(255, 255, 255, 18), pa));
      float a0 = -1.5707963f;
      for (int j = 0; j < S.nsys; ++j) {
        float sweep = (float)S.sys_t[j] / (float)tot * 6.2831853f * ring;
        if (sweep > 0.03f) draw_arc(rcx, rcy, rr, 16, a0, a0 + sweep - 0.025f, fade(cols[j % 5], pa));
        a0 += sweep;
      }
      if (S.nsys) snprintf(b, sizeof(b), "%d %%", (int)(S.sys_t[0] * 100 / tot * ring + 0.5f));
      else snprintf(b, sizeof(b), "—");
      st_text(ST_SEMI, rcx, rcy + 8, FS_SECTION, fade(S.nsys ? T.text : T.muted, pa), b, 1, 0);
      for (int j = 0; j < S.nsys; ++j) {
        float ly = cy + 72 + j * 30;
        float lx = rx + 144;
        round_rect(lx, ly - 11, 11, 11, 3, fade(cols[j % 5], pa));
        st_text(ST_REG, lx + 17, ly, 14, fade(T.text, pa), st_sys_name(S.sys_k[j]), 0, (int)(rx + rw - lx - 17 - 92));
        st_dur(S.sys_t[j], b, sizeof(b));
        st_text(ST_SEMI, rx + rw - 40, ly, 13, fade(T.text_soft, pa), b, 2, 0);
        if (j < 3) {
          int m = 2 - j;
          metal_rr(rx + rw - 34, ly - 15, 20, 20, 10, m, pa);
          snprintf(b, sizeof(b), "%d", j + 1);
          st_text(ST_SEMI, rx + rw - 24, ly, 11, fade(METAL_TEXT[m], pa), b, 1, 0);
        }
      }
    } else if (sec == 2) { /* paliers : badges metalliques (X : tous les trophees) */
      st_card(x, cy, w, 172, f, pa);
      st_text(ST_REG, x + w, y + 18, 13, fade(f ? T.acc : T.muted, pa), "X : tous les trophées", 2, 0);
      float bw = w / 5; /* 5 badges (Marathonien n'est pas montre : la plus longue session est dans Habitudes) */
      for (int k = 0; k < 5; ++k) {
        StBadge *bd = &st_badges[k];
        float ccx = x + bw * (k + 0.5f), ccy = cy + 44;
        float e = st_eb(st_seg(rv, 0.08f + 0.07f * k, 0.4f + 0.07f * k)), a = e * 2 > 1 ? 1 : e * 2;
        if (bd->metal < 0) a *= 0.55f;
        float s = 0.3f + 0.7f * e, R = 30 * s;
        if (a > 0.01f) {
          metal_rr(ccx - R, ccy - R, 2 * R, 2 * R, R, bd->metal, pa * a);
          disc(ccx, ccy, R - 5 * s, fade(C(0x08, 0x1A, 0x2D, 217), pa * a));
          si_draw(bd->icon, ccx, ccy, 26 * s, fade(bd->metal >= 0 ? METAL_ICON[bd->metal] : C(0x8A, 0x94, 0xA6, 255), pa * a));
          if (bd->metal >= 0) {
            metal_rr(ccx - 37 * s, ccy + 20 * s, 74 * s, 19 * s, 9.5f * s, bd->metal, pa * a);
            char up[16];
            snprintf(up, sizeof(up), "%s", L(metal_name(bd->metal)));
            for (char *c = up; *c; ++c) *c = (char)toupper((unsigned char)*c);
            st_text(ST_SEMI, ccx, ccy + 35 * s, 15, fade(METAL_TEXT[bd->metal], pa * a), up, 1, 0);
          }
        }
        st_text(ST_SEMI, ccx, cy + 100, 15, fade(bd->metal >= 0 ? T.text : T.text_soft, pa), bd->name, 1, (int)bw - 6);
        st_text(ST_REG, ccx, cy + 119, 12, fade(T.text_soft, pa), bd->value, 1, (int)bw - 6);
        float bl = bw * 0.72f;
        round_rect(ccx - bl / 2, cy + 130, bl, 5, 2.5f, fade(C(255, 255, 255, 26), pa));
        float pw = bl * bd->prog * st_eo(st_seg(rv, 0.3f, 1));
        round_rect(ccx - bl / 2, cy + 130, pw < 3 ? 3 : pw, 5, 2.5f,
                   fade(bd->metal >= 0 ? METAL[bd->metal][1] : C(0x64, 0x74, 0x8B, 255), pa));
        st_text(ST_REG, ccx, cy + 155, 12, fade(T.muted, pa), bd->next, 1, (int)bw - 4);
      }
    } else if (sec == 3) { /* habitudes : graphique des moments, faits */
      float lw = w * 0.52f, rw = w - lw - 10;
      st_card(x, cy, lw, 176, f, pa);
      static const char *when[4] = {"le matin", "l'après-midi", "le soir", "la nuit"};
      if (S.moment < 0) st_text(ST_SEMI, x + 14, cy + 28, FS_BODY, fade(T.text, pa), "Pas encore de partie notée", 0, (int)lw - 28);
      else {
        const char *a = L("Tu joues surtout");
        st_text(ST_SEMI, x + 14, cy + 28, FS_BODY, fade(T.text, pa), a, 0, 0);
        st_text(ST_SEMI, x + 14 + text_w(ST_SEMI, FS_BODY, a) + 6, cy + 28, FS_BODY, fade(MOMENT_COL[S.moment][2], pa), when[S.moment], 0, 0);
      }
      long long mx = 1;
      for (int k = 0; k < 4; ++k)
        if (S.mw[k] > mx) mx = S.mw[k];
      float cw = (lw - 28) / 4;
      static const char *mn[4] = {"Matin", "Après-midi", "Soir", "Nuit"};
      static const int mi[4] = {SI_LEVER, SI_SOLEIL, SI_COUCHER, SI_LUNE};
      for (int k = 0; k < 4; ++k) {
        float bx = x + 14 + cw * (k + 0.5f);
        int best = k == S.moment;
        float h = 78.0f * (float)S.mw[k] / (float)mx * st_eo(st_seg(rv, 0.05f + 0.08f * k, 0.55f + 0.08f * k));
        float bwid = cw - 16 < 50 ? cw - 16 : 50;
        if (h > 1) {
          int al = best ? 255 : 178;
          rr_grad(bx - bwid / 2, cy + 124 - h, bwid, h, 8, with_alpha(MOMENT_COL[k][0], al), with_alpha(MOMENT_COL[k][1], al), 0, 0, pa);
        }
        si_draw(mi[k], bx, cy + 142, 18, fade(best ? MOMENT_COL[k][2] : T.muted, pa));
        st_text(ST_REG, bx, cy + 166, 13, fade(best ? MOMENT_COL[k][2] : T.muted, pa), mn[k], 1, (int)cw);
      }
      float rx = x + lw + 10;
      st_card(rx, cy, rw, 176, f, pa);
      static const char *days[7] = {"Dimanche", "Lundi", "Mardi", "Mercredi", "Jeudi", "Vendredi", "Samedi"};
      for (int k = 0; k < 4; ++k) {
        float ry = cy + 38 + k * 38;
        static const int fi[4] = {SI_HORLOGE, SI_CALENDRIER, SI_FLAMME, SI_JOUER};
        static const char *fl[4] = {"Plus longue session", "Jour préféré", "Record d'affilée", "Partie moyenne"};
        si_draw(fi[k], rx + 22, ry - 5, 16, fade(T.acc, pa));
        if (k == 0) {
          if (S.longest > 0) {
            st_dur(S.longest, b2, sizeof(b2));
            if (S.longest_g) snprintf(b, sizeof(b), "%s · %s", b2, S.longest_g->title);
            else snprintf(b, sizeof(b), "%s", b2);
          } else snprintf(b, sizeof(b), "—");
        } else if (k == 1) snprintf(b, sizeof(b), "%s", S.fav_day >= 0 ? L(days[S.fav_day]) : "—");
        else if (k == 2) st_days_txt(S.best, b, sizeof(b));
        else if (S.avg > 0) st_dur(S.avg, b, sizeof(b));
        else snprintf(b, sizeof(b), "—");
        st_text(ST_REG, rx + 38, ry, 14, fade(T.text_soft, pa), fl[k], 0, (int)(rw * 0.5f) - 38);
        st_text(ST_SEMI, rx + rw - 12, ry, 14, fade(T.text, pa), b, 2, (int)(rw * 0.5f) - 6);
      }
    } else if (sec == 4 && S.forgot) { /* tu l'as oublie ? */
      st_card(x, cy, w, 116, f, pa);
      draw_thumb(S.forgot, x + 56, cy + 10, 84, 96, pa);
      snprintf(b, sizeof(b), L("%s t'attend"), S.forgot->title);
      st_text(ST_SEMI, x + 116, cy + 46, FS_SECTION, fade(T.text, pa), b, 0, (int)w - 116 - 170);
      Stat *stt = stat_find(S.forgot->id, 0);
      st_dur(stt ? stt->total : 0, b2, sizeof(b2));
      int dd = (int)(((long long)time(NULL) - S.forgot->last_played) / 86400);
      snprintf(b, sizeof(b), L("%s de jeu, plus lancé depuis %d jours."), b2, dd);
      st_text(ST_REG, x + 116, cy + 74, 14, fade(T.text_soft, pa), b, 0, (int)w - 116 - 170);
      round_rect(x + w - 156, cy + 40, 140, 36, 18, fade(T.acc, pa));
      draw_btn(x + w - 134, cy + 58, 'X', fade(T.btn_text, pa));
      st_text(ST_SEMI, x + w - 118, cy + 64, FS_BODY, fade(T.btn_text, pa), "Relancer", 0, 96);
    } else if (sec == 5) { /* bilan */
      if (f) glow(x, cy, w, 74, 14, 1.0f, pa);
      unsigned g3[3] = {C(0x2A, 0x1D, 0x5C, 255), C(0x13, 0x3E, 0x7C, 255), C(0x0C, 0x5D, 0x7A, 255)};
      rr_grad(x, cy, w, 74, 14, g3[0], g3[1], g3[2], 1, pa);
      round_outline(x, cy, w, 74, 14, fade(f ? T.acc : C(0xFF, 0xD7, 0x5E, 115), pa));
      struct tm m;
      st_tm((long long)time(NULL), &m);
      snprintf(b, sizeof(b), "%d", m.tm_year + 1900);
      st_text(ST_SEMI, x + 20, cy + 52, FS_HERO, fade(ST_GOLD, pa), b, 0, 0);
      float bx = x + 20 + text_w(ST_SEMI, FS_HERO, b) + 28; /* textes a droite de l'annee, avec de l'air */
      st_text(ST_SEMI, bx, cy + 32, FS_BODY, fade(ST_WHITE, pa), "Ton année de jeu est prête", 0, (int)(x + w - 180 - bx));
      st_text(ST_REG, bx, cy + 54, 15, fade(C(255, 255, 255, 190), pa), "Ton jeu de l'année, ton podium et plus encore", 0,
              (int)(x + w - 180 - bx));
      rr_grad(x + w - 168, cy + 20, 152, 34, 17, C(0xFF, 0xE5, 0x8A, 255), C(0xE9, 0xA7, 0x2C, 255), 0, 0, pa);
      draw_btn(x + w - 148, cy + 37, 'X', fade(C(0x4A, 0x30, 0x00, 255), pa));
      st_text(ST_SEMI, x + w - 132, cy + 43, FS_BODY, fade(C(0x4A, 0x30, 0x00, 255), pa), "Voir le bilan", 0, 110);
    }
  }
  vita2d_disable_clipping();
}

/* ====================================================================== trophees : page */

#define TR_CARD_H 84.0f
#define TR_GAP 10.0f
#define TR_GRID_Y 150.0f
#define TR_GRID_H (FOOTER_Y - 10 - TR_GRID_Y)

static int tr_shown(int *idx) {
  int n = 0;
  for (int i = 0; i < TR_N; ++i)
    if (tr_fam == 0 || tr_list[i].fam == tr_fam) idx[n++] = i;
  return n;
}

static void tr_input(int up, int down, int left, int right, int lt, int rt, int cross, int circle) {
  tr_make();
  int idx[TR_N], n = tr_shown(idx);
  if (tr_sheet) {
    if (cross || circle) tr_sheet = 0;
    return;
  }
  if (right && tr_sel < n - 1) ++tr_sel;
  if (left && tr_sel > 0) --tr_sel;
  if (down) tr_sel = tr_sel + 2 < n - 1 ? tr_sel + 2 : n - 1;
  if (up) tr_sel = tr_sel - 2 > 0 ? tr_sel - 2 : 0;
  if (rt || lt) {
    tr_fam = (tr_fam + (rt ? 1 : 4)) % 5;
    tr_sel = 0;
    tr_scroll = 0;
  }
  if (cross && n > 0) tr_sheet = 1;
  if (circle) tr_open = 0;
  /* la ligne choisie reste visible (2 colonnes) */
  float yy = (tr_sel / 2) * (TR_CARD_H + TR_GAP);
  if (yy - tr_scroll < 0) tr_scroll = yy;
  if (yy + TR_CARD_H - tr_scroll > TR_GRID_H) tr_scroll = yy + TR_CARD_H - TR_GRID_H;
}

/* Medaille ronde : metal (ou grise), disque sombre, icone. */
static void tr_medal(const Tro *t, float cx, float cy, float d, float pa) {
  int m = tr_metal_of(t->k, t->n);
  metal_rr(cx - d / 2, cy - d / 2, d, d, d / 2, m, pa);
  float in = d - 12;
  disc(cx, cy, in / 2, fade(C(0x08, 0x1A, 0x2D, 217), pa));
  si_draw(t->icon, cx, cy, d * 0.45f, fade(m >= 0 ? METAL_ICON[m] : C(0x8A, 0x94, 0xA6, 255), pa));
}

static void tr_draw(float pa) {
  tr_make();
  float x = CONTENT_X + g_ox, w = CONTENT_R - CONTENT_X;
  char b[96];
  st_text(ST_SEMI, x, 82, FS_SECTION, fade(T.text, pa), "Trophées", 0, 0);
  int cnt[4] = {0}, got = 0, tot = 0;
  for (int i = 0; i < TR_N; ++i) {
    int m = tr_metal_of(tr_list[i].k, tr_list[i].n);
    if (m >= 0) cnt[m]++;
    got += tr_list[i].k;
    tot += tr_list[i].n;
  }
  float cx = x + 120;
  for (int m = 3; m >= 0; --m) { /* platine, or, argent, bronze */
    metal_rr(cx, 64, 22, 22, 11, m, pa);
    round_outline_t(cx, 64, 22, 22, 11, 1.5f, fade(C(255, 255, 255, 150), pa));
    snprintf(b, sizeof(b), "%d", cnt[m]);
    st_text(ST_SEMI, cx + 28, 81, FS_BODY, fade(T.text, pa), b, 0, 0);
    cx += 58;
  }
  float tw = 220, tx = x + w - tw;
  st_text(ST_REG, tx, 70, 13, fade(T.muted, pa), "Paliers atteints", 0, 0);
  snprintf(b, sizeof(b), "%d / %d", got, tot);
  st_text(ST_SEMI, tx + tw, 70, 13, fade(T.text, pa), b, 2, 0);
  round_rect(tx, 78, tw, 8, 4, fade(C(255, 255, 255, 20), pa));
  float gw = tw * got / (tot > 0 ? tot : 1);
  unsigned gc[4] = {METAL[0][1], METAL[1][1], METAL[2][1], METAL[3][1]};
  if (gw > 8) grad_rect(tx, 78, gw, 8, gc, 4, 1);
  /* familles */
  float fx = x;
  for (int i = 0; i < 5; ++i) {
    int n = 0;
    for (int j = 0; j < TR_N; ++j) n += i == 0 || tr_list[j].fam == i;
    snprintf(b, sizeof(b), "%s  %d", L(tr_fams[i]), n);
    float lw = text_w(ST_SEMI, st_fs(14), b) + 24;
    int on = i == tr_fam;
    round_rect(fx, 102, lw, 30, 15, fade(on ? T.acc : with_alpha(T.card, 128), pa));
    st_text(on ? ST_SEMI : ST_REG, fx + lw / 2, 122, 14, fade(on ? T.btn_text : T.text_soft, pa), b, 1, 0);
    fx += lw + 8;
  }
  draw_hints((int)(x + w - 112), 124, 13, fade(T.muted, pa), "C Famille");
  /* grille : 2 colonnes */
  int idx[TR_N], n = tr_shown(idx);
  if (tr_sel >= n) tr_sel = n > 0 ? n - 1 : 0;
  tr_scroll_vis += (tr_scroll - tr_scroll_vis) * 0.2f;
  float cw = (w - TR_GAP) / 2;
  vita2d_set_clip_rectangle(0, (int)TR_GRID_Y, SCREEN_W, (int)(TR_GRID_Y + TR_GRID_H));
  vita2d_enable_clipping();
  for (int i = 0; i < n; ++i) {
    const Tro *t = &tr_list[idx[i]];
    float x2 = x + (i % 2) * (cw + TR_GAP), y2 = TR_GRID_Y + (i / 2) * (TR_CARD_H + TR_GAP) - tr_scroll_vis;
    if (y2 + TR_CARD_H < TR_GRID_Y || y2 > TR_GRID_Y + TR_GRID_H) continue;
    int f = i == tr_sel && g_zone == ZONE_CONTENT;
    st_card(x2, y2, cw, TR_CARD_H, f, pa);
    tr_medal(t, x2 + 40, y2 + TR_CARD_H / 2, 54, pa);
    float ix = x2 + 78, iw = cw - 90;
    int m = tr_metal_of(t->k, t->n);
    char up[24];
    snprintf(up, sizeof(up), "%s", m >= 0 ? L(metal_name(m)) : L("À débloquer"));
    for (char *c = up; *c; ++c) *c = (char)toupper((unsigned char)*c);
    st_text(ST_SEMI, ix, y2 + 24, 15, fade(T.text, pa), t->name, 0, (int)iw - text_w(ST_SEMI, 15, up) - 12);
    st_text(ST_SEMI, ix + iw, y2 + 23, 11, fade(m >= 0 ? METAL[m][1] : T.muted, pa), up, 2, 0);
    st_text(ST_REG, ix, y2 + 42, 12, fade(T.muted, pa), t->desc, 0, (int)iw);
    float stw = (iw - (t->n - 1) * 3) / t->n;
    for (int j = 0; j < t->n; ++j) {
      int mj = tr_metal_of(j + 1, t->n);
      round_rect(ix + j * (stw + 3), y2 + 51, stw, 7, 3.5f, fade(j < t->k ? METAL[mj][1] : C(255, 255, 255, 26), pa));
    }
    st_text(ST_REG, ix, y2 + 75, 12, fade(T.text_soft, pa), t->next, 0, (int)iw);
  }
  vita2d_disable_clipping();
  if (tr_sheet && n > 0) { /* fiche : tous les paliers */
    const Tro *t = &tr_list[idx[tr_sel]];
    fill_rect(0, 0, SCREEN_W, 544, C(2, 6, 16, 184));
    float sw = 720, sx = (SCREEN_W - sw) / 2, sy = 130, sh = 270;
    rr_grad(sx, sy, sw, sh, 22, C(0x14, 0x30, 0x5A, 255), C(0x0B, 0x1A, 0x33, 255), 0, 0, 1);
    round_outline(sx, sy, sw, sh, 22, T.card_border);
    tr_medal(t, sx + 62, sy + 60, 76, 1);
    st_text(ST_SEMI, sx + 116, sy + 54, FS_SECTION, T.text, t->name, 0, (int)sw - 140);
    snprintf(b, sizeof(b), "%s  ·  %s", L(t->desc), t->next);
    st_text(ST_REG, sx + 116, sy + 80, 14, T.muted, b, 0, (int)sw - 140);
    float lw = (sw - 48 - (t->n - 1) * 8) / t->n;
    for (int j = 0; j < t->n; ++j) {
      float lx = sx + 24 + j * (lw + 8), ly = sy + 116;
      int mj = tr_metal_of(j + 1, t->n), reached = j < t->k, cur = j == t->k;
      round_rect(lx, ly, lw, 96, 12, C(255, 255, 255, reached || cur ? 18 : 8));
      round_outline_t(lx, ly, lw, 96, 12, cur ? 2.0f : 1.0f, cur ? T.acc : C(255, 255, 255, 20));
      if (reached) metal_rr(lx + lw / 2 - 13, ly + 10, 26, 26, 13, mj, 1);
      else disc(lx + lw / 2, ly + 23, 13, C(0x3A, 0x44, 0x56, 255));
      st_text(ST_SEMI, lx + lw / 2, ly + 60, 15, reached || cur ? T.text : T.muted, t->tiers[j], 1, (int)lw - 6);
      if (cur) snprintf(b, sizeof(b), "%s · %d %%", L(metal_name(mj)), (int)(t->prog * 100));
      else snprintf(b, sizeof(b), "%s", L(metal_name(mj)));
      st_text(ST_REG, lx + lw / 2, ly + 80, 11, T.muted, b, 1, (int)lw - 6);
    }
    st_text(ST_REG, sx + 24, sy + sh - 18, 13, T.text_soft, "Bronze, argent puis or au fil des paliers · Platine : le dernier palier",
            0, (int)sw - 48);
  }
}

/* ====================================================================== bilan de l'annee */

typedef struct {
  int k; /* 0 confetti, 1 etincelle, 2 fusee */
  float x, y, vx, vy, r, vr, w, h, flip, life, dec, ty;
  unsigned c;
  int slow;
} StP;
#define RC_MAXP 700
static StP rc_p[RC_MAXP];
static int rc_np;
static float rc_stars[140][4];
static int rc_nstars;
static float rc_shoot[8][3];
static int rc_nshoot, rc_shooting;
static float rc_t, rc_prev_t;
static int rc_first;
static unsigned rc_seed = 7;
static float rc_rnd(void) {
  rc_seed = rc_seed * 1103515245u + 12345u;
  return (float)((rc_seed >> 8) & 0xFFFF) / 65536.0f;
}
static const unsigned rc_conf[10] = {C(0xFF, 0xD7, 0x5E, 255), C(0xF2, 0xC9, 0x4C, 255), C(0xFF, 0xF1, 0xA8, 255),
    C(0xD9, 0xDF, 0xE8, 255), C(0xFF, 0xFF, 0xFF, 255), C(0xD9, 0x89, 0x4A, 255), C(0xFF, 0xB3, 0x7A, 255),
    C(0x4F, 0xB3, 0xFF, 255), C(0xFF, 0x6B, 0x9A, 255), C(0x7E, 0xE0, 0x8A, 255)};

static StP *rc_new(void) { return rc_np < RC_MAXP ? &rc_p[rc_np++] : NULL; }
static void rc_confetti(int n, float x, float y, float spread) {
  for (int i = 0; i < n; ++i) {
    StP *p = rc_new();
    if (!p) return;
    float a = -1.5707963f + (rc_rnd() - 0.5f) * 2.4f * spread, sp = 5 + rc_rnd() * 9;
    memset(p, 0, sizeof(*p));
    p->x = x;
    p->y = y;
    p->vx = cosf(a) * sp;
    p->vy = sinf(a) * sp;
    p->c = rc_conf[(int)(rc_rnd() * 10) % 10];
    p->r = rc_rnd() * 6.28f;
    p->vr = (rc_rnd() - 0.5f) * 0.4f;
    p->w = 6 + rc_rnd() * 7;
    p->h = 4 + rc_rnd() * 5;
    p->flip = rc_rnd() * 6.28f;
    p->life = 1;
  }
}
static void rc_rain(int n) {
  for (int i = 0; i < n; ++i) {
    StP *p = rc_new();
    if (!p) return;
    memset(p, 0, sizeof(*p));
    p->x = rc_rnd() * SCREEN_W;
    p->y = -20 - rc_rnd() * 400;
    p->vx = (rc_rnd() - 0.5f) * 2;
    p->vy = 1 + rc_rnd() * 2;
    p->c = rc_conf[(int)(rc_rnd() * 10) % 10];
    p->r = rc_rnd() * 6.28f;
    p->vr = (rc_rnd() - 0.5f) * 0.3f;
    p->w = 6 + rc_rnd() * 7;
    p->h = 4 + rc_rnd() * 5;
    p->flip = rc_rnd() * 6.28f;
    p->life = 1;
    p->slow = 1;
  }
}
static void rc_rocket(float x, float ty, unsigned c) {
  StP *p = rc_new();
  if (!p) return;
  memset(p, 0, sizeof(*p));
  p->k = 2;
  p->x = x;
  p->y = 544;
  p->vx = (rc_rnd() - 0.5f) * 1.5f;
  p->vy = -(8 + rc_rnd() * 2);
  p->c = c;
  p->ty = ty;
  p->life = 1;
}
static void rc_burst(float x, float y, unsigned c) {
  for (int i = 0; i < 70; ++i) {
    StP *p = rc_new();
    if (!p) return;
    float a = rc_rnd() * 6.28f, sp = 1 + rc_rnd() * 4.2f;
    memset(p, 0, sizeof(*p));
    p->k = 1;
    p->x = x;
    p->y = y;
    p->vx = cosf(a) * sp;
    p->vy = sinf(a) * sp;
    p->c = rc_rnd() < 0.3f ? rc_conf[(int)(rc_rnd() * 8) % 8] : c;
    p->life = 1;
    p->dec = 0.008f + rc_rnd() * 0.01f;
  }
}
static void rc_make_stars(int n) {
  rc_nstars = n > 140 ? 140 : n;
  rc_nshoot = 0;
  for (int i = 0; i < rc_nstars; ++i) {
    rc_stars[i][0] = rc_rnd() * SCREEN_W;
    rc_stars[i][1] = rc_rnd() * 544;
    rc_stars[i][2] = rc_rnd() * 1.6f + 0.3f;
    rc_stars[i][3] = rc_rnd() * 6.28f;
  }
}
static void rc_step(float dt) { /* dt en images (1 = 1/60 s) */
  if (rc_shooting && rc_nshoot < 8 && rc_rnd() < 0.012f * dt) {
    rc_shoot[rc_nshoot][0] = 200 + rc_rnd() * (SCREEN_W - 300);
    rc_shoot[rc_nshoot][1] = rc_rnd() * 150;
    rc_shoot[rc_nshoot][2] = 1;
    ++rc_nshoot;
  }
  for (int i = 0; i < rc_nshoot; ++i) {
    rc_shoot[i][0] -= 9 * dt;
    rc_shoot[i][1] += 3.5f * dt;
    rc_shoot[i][2] -= 0.025f * dt;
    if (rc_shoot[i][2] <= 0) {
      memcpy(rc_shoot[i], rc_shoot[--rc_nshoot], sizeof(rc_shoot[i]));
      --i;
    }
  }
  int born_n = 0;
  float bx[16], by[16];
  unsigned bc[16];
  for (int i = 0; i < rc_np; ++i) {
    StP *p = &rc_p[i];
    if (p->k == 0) {
      p->vy += (p->slow ? 0.02f : 0.22f) * dt;
      p->vx *= powf(0.985f, dt);
      if (!p->slow) p->vy *= powf(0.985f, dt);
      if (p->vy > 3.2f) p->vy = 3.2f;
      p->x += (p->vx + sinf(rc_t * 3 + p->flip) * 0.6f) * dt;
      p->y += p->vy * dt;
      p->r += p->vr * dt;
    } else if (p->k == 1) {
      p->vy += 0.04f * dt;
      p->vx *= powf(0.985f, dt);
      p->vy *= powf(0.985f, dt);
      p->x += p->vx * dt;
      p->y += p->vy * dt;
      p->life -= p->dec * dt;
    } else {
      p->x += p->vx * dt;
      p->y += p->vy * dt;
      p->vy += 0.12f * dt;
      if (p->y <= p->ty || p->vy >= 0) {
        p->life = 0;
        if (born_n < 16) {
          bx[born_n] = p->x;
          by[born_n] = p->y;
          bc[born_n++] = p->c;
        }
      }
    }
  }
  int j = 0;
  for (int i = 0; i < rc_np; ++i)
    if (rc_p[i].life > 0 && rc_p[i].y < 600) rc_p[j++] = rc_p[i];
  rc_np = j;
  for (int i = 0; i < born_n; ++i) rc_burst(bx[i], by[i], bc[i]);
}
static void rc_fx_draw(void) {
  for (int i = 0; i < rc_nstars; ++i)
    disc(rc_stars[i][0], rc_stars[i][1], rc_stars[i][2],
         C(255, 255, 255, (int)(255 * (0.35f + 0.65f * fabsf(sinf(rc_t * 1.3f + rc_stars[i][3]))))));
  for (int i = 0; i < rc_nshoot; ++i) {
    float x = rc_shoot[i][0], y = rc_shoot[i][1];
    vita2d_color_vertex *v = vtx_alloc(4);
    if (v) {
      vtx_set(&v[0], x, y - 1, C(255, 255, 255, (int)(255 * rc_shoot[i][2])));
      vtx_set(&v[1], x, y + 1, C(255, 255, 255, (int)(255 * rc_shoot[i][2])));
      vtx_set(&v[2], x + 90, y - 36, C(255, 255, 255, 0));
      vtx_set(&v[3], x + 90, y - 34, C(255, 255, 255, 0));
      vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, 4);
    }
  }
  for (int i = 0; i < rc_np; ++i) {
    StP *p = &rc_p[i];
    if (p->k == 0) {
      float sy = fabsf(cosf(rc_t * 5 + p->flip));
      quad_rot(p->x, p->y, p->w, p->h * (sy < 0.15f ? 0.15f : sy), p->r, p->c);
    } else if (p->k == 1) disc(p->x, p->y, 2.2f, fade(p->c, p->life > 1 ? 1 : p->life));
    else disc(p->x, p->y, 2.5f, C(0xFF, 0xF6, 0xD0, 255));
  }
}

/* Fond de chaque ecran : degrade radial (cercles concentriques) ou lineaire. */
static void rc_radial(float cx, float cy, float r, unsigned c0, float s1, unsigned c1, unsigned c2) {
  fill_rect(0, 0, SCREEN_W, 544, c2);
  enum { N = 40 };
  vita2d_color_vertex *v = vtx_alloc(2 * (N + 1) * 2);
  if (!v) return;
  /* anneau interieur (c0 -> c1) puis exterieur (c1 -> c2) */
  float r1 = r * s1;
  int k = 0;
  for (int i = 0; i <= N; ++i) {
    float a = 6.2831853f * i / N;
    vtx_set(&v[k++], cx, cy, c0);
    vtx_set(&v[k++], cx + cosf(a) * r1, cy + sinf(a) * r1, c1);
  }
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, k);
  vita2d_color_vertex *v2 = vtx_alloc(2 * (N + 1));
  if (!v2) return;
  k = 0;
  for (int i = 0; i <= N; ++i) {
    float a = 6.2831853f * i / N;
    vtx_set(&v2[k++], cx + cosf(a) * r1, cy + sinf(a) * r1, c1);
    vtx_set(&v2[k++], cx + cosf(a) * r, cy + sinf(a) * r, c2);
  }
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v2, k);
}
static void rc_bg(int p) {
  float W = SCREEN_W, H = 544;
  switch (p) {
  case 0: rc_radial(0.5f * W, 1.1f * H, 0.8f * W, C(0x2B, 0x4F, 0x9A, 255), 0.45f, C(0x10, 0x1A, 0x42, 255), C(0x05, 0x08, 0x18, 255)); break;
  case 1: rc_radial(0.2f * W, 0, 0.9f * W, C(0x0F, 0x6B, 0x8F, 255), 0.5f, C(0x0B, 0x27, 0x52, 255), C(0x06, 0x0B, 0x1F, 255)); break;
  case 2: rc_radial(0.5f * W, 0.5f * H, 0.7f * W, C(0x6B, 0x3D, 0x0A, 255), 0.55f, C(0x2A, 0x16, 0x38, 255), C(0x0B, 0x07, 0x16, 255)); break;
  case 3: {
    unsigned c[3] = {C(0x1D, 0x2A, 0x6B, 255), C(0x0E, 0x1A, 0x3D, 255), C(0x2A, 0x1B, 0x4F, 255)};
    grad_rect(0, 0, W, H, c, 3, 1);
    break;
  }
  case 4: {
    unsigned c[3] = {C(0x05, 0x0A, 0x24, 255), C(0x14, 0x20, 0x5A, 255), C(0x2C, 0x2F, 0x7A, 255)};
    grad_rect(0, 0, W, H, c, 3, 0);
    break;
  }
  case 5: rc_radial(0.5f * W, H, 0.9f * W, C(0x2C, 0x3F, 0x8F, 255), 0.55f, C(0x12, 0x1A, 0x45, 255), C(0x07, 0x0A, 0x1E, 255)); break;
  default: rc_radial(0.5f * W, H, W, C(0x3B, 0x1D, 0x66, 255), 0.55f, C(0x12, 0x12, 0x3D, 255), C(0x05, 0x06, 0x1A, 255)); break;
  }
}

static int rc_pages(int *out) {
  int n = 0;
  out[n++] = 0;
  out[n++] = 1;
  if (Y.ntop) out[n++] = 2;
  if (Y.sys_k >= 0) out[n++] = 3;
  if (Y.longest > 0) out[n++] = 4;
  if (Y.ntop >= 2) out[n++] = 5;
  out[n++] = 6;
  return n;
}

static void rc_page_start(void) {
  rc_t = rc_prev_t = 0;
  rc_np = 0;
  int pg[7], n = rc_pages(pg), p = pg[rc_page < n ? rc_page : n - 1];
  rc_make_stars(p == 0 || p == 4 || p == 6 ? 140 : p == 2 ? 40 : 0);
  rc_shooting = p == 0 || p == 4;
  if (!rc_first) sfx_play(SFX_WHOOSH, 100);
  rc_first = 0;
}

static void rc_show(int y) {
  st_year_sum(y);
  rc_open = 1;
  rc_page = 0;
  rc_first = 1;
  sfx_prepare();
  rc_page_start();
  char v[8];
  const char *seen = custom_get("bilan_vu");
  if (!seen || atoi(seen) < y) {
    snprintf(v, sizeof(v), "%d", y);
    custom_set("bilan_vu", v);
    custom_save();
  }
}

/* Ouverture automatique : a partir du 20 decembre, ou en janvier pour l'annee passee (une fois). */
static void rc_auto(void) {
  static int done;
  if (done) return;
  done = 1;
  sfx_prepare(); /* sons du bilan lus en arriere-plan des le demarrage */
  struct tm m;
  st_tm((long long)time(NULL), &m);
  int y = m.tm_year + 1900, target = 0;
  const char *s = custom_get("bilan_vu");
  int seen = s ? atoi(s) : 0;
  if (m.tm_mon == 11 && m.tm_mday >= 20 && seen < y) target = y;
  else if (m.tm_mon == 0 && seen < y - 1) target = y - 1;
  if (!target) return;
  st_year_sum(target);
  if (Y.total > 0) rc_show(target);
}

static void rc_input(unsigned pressed) {
  int pg[7], n = rc_pages(pg);
  if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_RIGHT | SCE_CTRL_RTRIGGER)) {
    if (rc_page < n - 1) {
      ++rc_page;
      rc_page_start();
    } else rc_open = 0;
  } else if (pressed & (SCE_CTRL_LEFT | SCE_CTRL_LTRIGGER)) {
    if (rc_page > 0) {
      --rc_page;
      rc_page_start();
    }
  } else if (pressed & SCE_CTRL_CIRCLE) rc_open = 0;
}

/* Evenement a l'instant a (secondes) de l'ecran : vrai une seule fois. */
static int rc_at(float a) { return rc_prev_t < a && rc_t >= a; }

static void rc_events(int p) {
  float cx = SCREEN_W / 2.0f;
  /* compteurs qui defilent : petits tics */
  float t0 = -1, t1 = -1;
  if (p == 1) t0 = 0.3f, t1 = 1.7f;
  else if (p == 3) t0 = 0.3f, t1 = 1.6f;
  else if (p == 4) t0 = 0.25f, t1 = 1.5f;
  if (t0 >= 0)
    for (float a = t0; a < t1; a += 0.08f)
      if (rc_at(a)) sfx_play(SFX_TICK, 100);
  switch (p) {
  case 0:
    if (rc_at(0.001f)) sfx_play(SFX_INTRO, 100);
    if (rc_at(0.7f)) rc_confetti(60, cx, 300, 0.9f);
    break;
  case 1:
    if (rc_at(1.8f)) {
      sfx_play(SFX_CHIME_HI, 100);
      rc_confetti(30, cx, 260, 0.6f);
    }
    break;
  case 2:
    if (rc_at(0.001f)) sfx_play(SFX_DRUMROLL, 100);
    if (rc_at(1.45f)) {
      sfx_play(SFX_FANFARE, 100);
      rc_confetti(140, cx, 270, 1.2f);
    }
    if (rc_at(1.85f)) {
      rc_confetti(60, cx - 330, 400, 0.7f);
      sfx_play(SFX_POP, 100);
    }
    if (rc_at(2.05f)) {
      rc_confetti(60, cx + 330, 400, 0.7f);
      sfx_play(SFX_POP, 100);
    }
    break;
  case 3:
    if (rc_at(1.6f)) sfx_play(SFX_CHIME, 100);
    break;
  case 4:
    if (rc_at(1.5f)) sfx_play(SFX_BELL, 100);
    break;
  case 5: { /* du dernier au premier, puis le podium */
    float a = 0.7f;
    for (int r = Y.ntop - 1; r >= 0; --r) {
      if (rc_at(a)) sfx_play(r <= 2 ? SFX_GOLD + r : SFX_TICK, 100);
      if (r == 0 && rc_at(a + 0.25f)) {
        sfx_play(SFX_PODIUM, 100);
        rc_confetti(120, cx, 230, 1);
      }
      a += 0.52f;
    }
    break;
  }
  default: {
    if (rc_at(0.001f)) {
      sfx_play(SFX_FINALE, 100);
      rc_rain(160);
    }
    static const unsigned cols[5] = {C(0xFF, 0xD7, 0x5E, 255), C(0xD9, 0xDF, 0xE8, 255), C(0xD9, 0x89, 0x4A, 255),
                                     C(0x4F, 0xB3, 0xFF, 255), C(0xFF, 0x6B, 0x9A, 255)};
    for (int i = 0; i < 7; ++i)
      if (rc_at(1.3f + i * 0.65f)) {
        rc_rocket(150 + rc_rnd() * (SCREEN_W - 300), 80 + rc_rnd() * 160, cols[i % 5]);
        sfx_play(SFX_FIREWORK, 60);
      }
    for (int i = 0; i < 3; ++i)
      if (rc_at(1.3f + 7 * 0.65f + 0.5f + i * 0.3f)) {
        rc_rocket(SCREEN_W * (0.2f + 0.3f * i), 110, cols[i]);
        sfx_play(SFX_FIREWORK, 60);
      }
    break;
  }
  }
}

/* Texte qui monte en fondu (debut a, duree d). */
static float rc_e(float a, float d) { return st_eo((rc_t - a) / d); }
static float rc_b(float a, float d) { return st_eb((rc_t - a) / d); }

static void rc_draw(float dt) {
  int pg[7], n = rc_pages(pg);
  if (rc_page >= n) rc_page = n - 1;
  int p = pg[rc_page];
  rc_prev_t = rc_t;
  rc_t += dt;
  rc_events(p);
  rc_step(dt * 60);
  float cx = SCREEN_W / 2.0f, W = SCREEN_W, H = 544, t = rc_t;
  char b[128], b2[64];
  unsigned kick = C(0xFF, 0xE0, 0x8A, 255), soft = C(255, 255, 255, 199);
  rc_bg(p);
  /* decor */
  if (p == 0) { /* projecteurs */
    for (int i = 0; i < 2; ++i) {
      float sx = (i == 0 ? 0.2f : 0.8f) * W, ang = (i == 0 ? 1 : -1) * 0.4887f * sinf(t * 0.9f + i);
      float ox = sx, oy = H + 60, co = cosf(ang), si = sinf(ang);
      float lx[4] = {-15, 15, 130, -130}, ly[4] = {0, 0, -H - 160, -H - 160};
      vita2d_color_vertex *v = vtx_alloc(4);
      if (v) {
        int order[4] = {0, 1, 3, 2};
        for (int k = 0; k < 4; ++k) {
          int q = order[k];
          vtx_set(&v[k], ox + lx[q] * co - ly[q] * si, oy + lx[q] * si + ly[q] * co, q < 2 ? C(0xA0, 0xD2, 0xFF, 89) : C(0xA0, 0xD2, 0xFF, 0));
        }
        vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, 4);
      }
    }
  } else if (p == 1) { /* horloges qui flottent */
    for (int i = 0; i < 7; ++i) {
      float fx = ((i * 137) % 100) / 100.0f, fy = ((i * 61 + 10) % 90) / 100.0f;
      si_draw(SI_HORLOGE, fx * W, fy * H + sinf(t * 1.05f + i) * 14, 26 + (i * 13) % 40, C(0x7F, 0xD3, 0xFF, 56));
    }
  } else if (p == 2 && t > 1.45f) { /* rayons dores qui tournent, laurier */
    float a = rc_e(1.45f, 0.6f), ccx = cx, ccy = 250;
    for (int i = 0; i < 18; ++i) {
      float a0 = (i * 20 + t * 12) * 0.0174533f, a1 = a0 + 8 * 0.0174533f;
      vita2d_color_vertex *v = vtx_alloc(3);
      if (!v) break;
      vtx_set(&v[0], ccx, ccy, C(0xFF, 0xD7, 0x5E, (int)(82 * a)));
      vtx_set(&v[1], ccx + cosf(a0) * 520, ccy + sinf(a0) * 520, C(0xFF, 0xD7, 0x5E, 0));
      vtx_set(&v[2], ccx + cosf(a1) * 520, ccy + sinf(a1) * 520, C(0xFF, 0xD7, 0x5E, 0));
      vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, v, 3);
    }
    float ls = rc_b(1.65f, 0.8f);
    static vita2d_texture *crown;
    static int crown_tried;
    if (!crown_tried) {
      crown_tried = 1;
      crown = vita2d_load_PNG_file("app0:assets/stats/couronne.png");
    }
    if (crown) { /* couronne.png : centree sur la jaquette, a sa taille, avec le meme rebond */
      float cw = vita2d_texture_get_width(crown) * ls, chh = vita2d_texture_get_height(crown) * ls;
      if (ls > 0.01f) vita2d_draw_texture_scale(crown, ccx - cw / 2, ccy - chh / 2, ls, ls);
    }
    for (int i = 0; !crown && i < 10; ++i) {
      float an = (115 + i * 14) * 0.0174533f;
      float lx = ccx + cosf(an) * 140 * ls, ly = ccy - sinf(an) * 140 * ls;
      float rot = (-(115 + i * 14 + 90) + 35) * 0.0174533f;
      unsigned lc = mix(METAL[2][0], METAL[2][2], i / 10.0f);
      oval_rot(lx, ly, 17 * ls, 7 * ls, rot, lc);
      oval_rot(2 * ccx - lx, ly, 17 * ls, 7 * ls, -rot, lc);
    }
  } else if (p == 3) { /* formes de manette qui flottent */
    for (int i = 0; i < 14; ++i) {
      float px = ((i * 137) % 100) / 100.0f * W, py = ((i * 61 + 10) % 90) / 100.0f * H + sinf(t * 1.05f + i) * 14;
      float r = 13 + (i * 13) % 20;
      unsigned col = C(0x9F, 0xB7, 0xFF, 56);
      int sh = i % 4;
      if (sh == 1) draw_ring(px, py, r, 3, col);
      else if (sh == 2) {
        quad_rot(px, py, r * 2.8f, 3, 0.785f, col);
        quad_rot(px, py, r * 2.8f, 3, -0.785f, col);
      } else if (sh == 3) round_outline_t(px - r, py - r, 2 * r, 2 * r, 1, 3, col);
      else {
        float x0 = px, y0 = py - r, x1 = px + r, y1 = py + r * 0.8f, x2 = px - r;
        quad_rot((x0 + x1) / 2, (y0 + y1) / 2, sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)), 3, atan2f(y1 - y0, x1 - x0), col);
        quad_rot((x1 + x2) / 2, y1, x1 - x2, 3, 0, col);
        quad_rot((x2 + x0) / 2, (y1 + y0) / 2, sqrtf((x0 - x2) * (x0 - x2) + (y0 - y1) * (y0 - y1)), 3, atan2f(y0 - y1, x0 - x2), col);
      }
    }
  } else if (p == 4) { /* lune */
    float a = rc_b(0, 0.8f), mx = W - 150, my = 100, r = 55 * a;
    if (r > 1) {
      /* halo qui s'estompe doucement */
      rr_band(mx - r, my - r, 2 * r, 2 * r, r, r * 0.5f, C(0xFF, 0xF0, 0xB4, 85), C(0xFF, 0xF0, 0xB4, 38));
      rr_band(mx - 1.5f * r, my - 1.5f * r, 3 * r, 3 * r, 1.5f * r, r * 0.6f, C(0xFF, 0xF0, 0xB4, 38), C(0xFF, 0xF0, 0xB4, 12));
      rr_band(mx - 2.1f * r, my - 2.1f * r, 4.2f * r, 4.2f * r, 2.1f * r, r * 0.9f, C(0xFF, 0xF0, 0xB4, 12), C(0xFF, 0xF0, 0xB4, 0));
      /* disque, plus clair en haut a gauche, assombri sur le bord */
      disc(mx, my, r, C(0xF4, 0xE6, 0xAE, 255));
      disc(mx - 0.22f * r, my - 0.22f * r, 0.55f * r, C(0xFF, 0xFB, 0xE6, 120));
      rr_band(mx - 0.22f * r - 0.55f * r, my - 0.22f * r - 0.55f * r, 1.1f * r, 1.1f * r, 0.55f * r, 0.25f * r,
              C(0xFF, 0xFB, 0xE6, 120), C(0xFF, 0xFB, 0xE6, 0));
      rr_band(mx - r, my - r, 2 * r, 2 * r, r, -0.3f * r, C(0xB8, 0x9C, 0x58, 170), C(0xB8, 0x9C, 0x58, 0));
      /* mers (taches sombres floues) */
      static const float mers[4][3] = {{-0.25f, -0.1f, 0.3f}, {0.2f, 0.22f, 0.24f}, {0.3f, -0.3f, 0.15f}, {-0.1f, 0.42f, 0.12f}};
      for (int i = 0; i < 4; ++i) {
        float ox = mx + mers[i][0] * r, oy = my + mers[i][1] * r, mr = mers[i][2] * r;
        disc(ox, oy, mr, C(0xB3, 0x9B, 0x58, 80));
        rr_band(ox - mr, oy - mr, 2 * mr, 2 * mr, mr, mr * 0.5f, C(0xB3, 0x9B, 0x58, 80), C(0xB3, 0x9B, 0x58, 0));
      }
      /* crateres : creux sombre et bord eclaire en bas a droite */
      static const float cr[6][3] = {{-0.42f, 0.33f, 0.11f}, {0.1f, -0.45f, 0.09f}, {0.45f, 0.1f, 0.12f},
                                     {-0.05f, 0.1f, 0.07f}, {-0.55f, -0.25f, 0.07f}, {0.22f, 0.55f, 0.08f}};
      for (int i = 0; i < 6; ++i) {
        float ox = mx + cr[i][0] * r, oy = my + cr[i][1] * r, q = cr[i][2] * r;
        disc(ox, oy, q, C(0xA8, 0x8F, 0x4E, 128));
        disc(ox + q * 0.25f, oy + q * 0.25f, q * 0.78f, C(0xF4, 0xE6, 0xAE, 204));
        disc(ox + q * 0.1f, oy + q * 0.1f, q * 0.5f, C(0xA8, 0x8F, 0x4E, 51));
      }
    }
  }
  rc_fx_draw();
  /* contenu */
  switch (p) {
  case 0: {
    float e = rc_e(0.3f, 0.7f), s = rc_b(0.6f, 0.8f), e2 = rc_e(1.1f, 0.7f);
    int w = spaced(ST_REG, 0, 0, FS_SMALL, 0, "TON ANNÉE SUR AREA PLAY", SPACING, 0);
    spaced(ST_REG, (int)(cx - w / 2), (int)(196 + (1 - e) * 26), FS_SMALL, fade(kick, e), "TON ANNÉE SUR AREA PLAY", SPACING, 1);
    snprintf(b, sizeof(b), "%d", Y.y);
    if (s > 0.01f) st_text_big(cx, 320 + (1 - s) * 40, 110, fade(ST_GOLD, s * 2 > 1 ? 1 : s * 2), b, 1, 0);
    st_text(ST_REG, cx, 378 + (1 - e2) * 26, FS_SECTION, fade(soft, e2), "Prêt à revivre tes meilleurs moments ?", 1, 0);
    break;
  }
  case 1: {
    float e = rc_e(0, 0.7f), e2 = rc_e(0.2f, 0.7f), e3 = rc_e(1.6f, 0.7f);
    int w = spaced(ST_REG, 0, 0, FS_SMALL, 0, "CETTE ANNÉE, TU AS JOUÉ", SPACING, 0);
    spaced(ST_REG, (int)(cx - w / 2), (int)(196 + (1 - e) * 26), FS_SMALL, fade(kick, e), "CETTE ANNÉE, TU AS JOUÉ", SPACING, 1);
    st_dur((long long)(Y.total * rc_e(0.3f, 1.5f)), b, sizeof(b));
    st_text_big(cx, 320 + (1 - e2) * 26, 96, fade(ST_WHITE, e2), b, 1, (int)W - 80);
    int dd = (int)(Y.total / 86400);
    b[0] = 0;
    if (dd >= 1) snprintf(b, sizeof(b), L(dd == 1 ? "soit 1 jour complet" : "soit %d jours complets"), dd);
    if (Y.launches > 0) {
      snprintf(b2, sizeof(b2), L("%d parties"), Y.launches);
      snprintf(b + strlen(b), sizeof(b) - strlen(b), "%s%s", b[0] ? " · " : "", b2);
    }
    snprintf(b2, sizeof(b2), L(Y.games == 1 ? "%d jeu" : "%d jeux"), Y.games);
    snprintf(b + strlen(b), sizeof(b) - strlen(b), "%s%s", b[0] ? " · " : "", b2);
    st_text(ST_REG, cx, 380 + (1 - e3) * 26, FS_SECTION, fade(soft, e3), b, 1, (int)W - 80);
    break;
  }
  case 2: {
    Game *g = Y.top_g[0];
    float e = rc_e(0, 0.6f);
    int w = spaced(ST_REG, 0, 0, FS_SMALL, 0, "TON JEU DE L'ANNÉE", SPACING, 0);
    spaced(ST_REG, (int)(cx - w / 2), 70, FS_SMALL, fade(kick, e), "TON JEU DE L'ANNÉE", SPACING, 1);
    if (t < 1.45f) {
      st_text_big(cx + 4 * sinf(t * 35), 300, 96, C(255, 255, 255, 217), "?", 1, 0); /* il tremble */
    } else if (g) {
      float s = rc_b(1.45f, 0.8f), a = s * 2 > 1 ? 1 : s * 2, sz = 0.2f + 0.8f * s;
      draw_thumb(g, cx, 250 - 90 * sz, 200 * sz, 180 * sz, a);
      float e2 = rc_e(1.75f, 0.7f), e3 = rc_e(2.05f, 0.7f);
      st_text_big(cx, 440 + (1 - e2) * 26, 40, fade(ST_GOLD, e2), g->title, 1, (int)W - 80);
      st_dur(Y.top_t[0], b2, sizeof(b2));
      snprintf(b, sizeof(b), L("%s · ta 1re place de l'année"), b2);
      st_text(ST_REG, cx, 474 + (1 - e3) * 26, FS_SECTION, fade(soft, e3), b, 1, 0);
    }
    break;
  }
  case 3: {
    float e = rc_e(0, 0.7f);
    int w = spaced(ST_REG, 0, 0, FS_SMALL, 0, "TA CONSOLE DE L'ANNÉE", SPACING, 0);
    spaced(ST_REG, (int)(cx - w / 2), (int)(110 + (1 - e) * 26), FS_SMALL, fade(kick, e), "TA CONSOLE DE L'ANNÉE", SPACING, 1);
    int pc = Y.total > 0 ? (int)(Y.sys_t * 100 / Y.total) : 0;
    float rr = rc_e(0.3f, 1.4f), rcx = cx - 190, s = rc_b(0, 0.8f), sz = 0.2f + 0.8f * s, a = s * 2 > 1 ? 1 : s * 2;
    draw_ring(rcx, 290, 104 * sz, 22 * sz, C(255, 255, 255, (int)(26 * a)));
    float sweep = pc * 0.0628318f * rr;
    if (sweep > 0.02f) draw_arc(rcx, 290, 104 * sz, 22 * sz, -1.5707963f, -1.5707963f + sweep, fade(C(0x4F, 0xB3, 0xFF, 255), a));
    if (sweep > 0.02f) draw_arc(rcx, 290, 104 * sz, 22 * sz, -1.5707963f + sweep * 0.5f, -1.5707963f + sweep, fade(C(0xA7, 0x8B, 0xFA, 255), a * 0.6f));
    snprintf(b, sizeof(b), "%d %%", (int)(pc * rr + 0.5f));
    st_text_big(rcx, 306, 46, fade(ST_WHITE, a), b, 1, 0);
    float tx = cx - 30, e2 = rc_e(0.4f, 0.7f), e3 = rc_e(0.7f, 0.7f), e1 = rc_e(0.3f, 0.7f);
    vita2d_texture *img = st_sys_image(Y.sys_k);
    if (img && e1 > 0.01f) { /* image de la console (Jeux > ses tuiles), 300 x 90 au plus, calee a gauche */
      float iw = vita2d_texture_get_width(img), ih = vita2d_texture_get_height(img), k = 300 / iw;
      if (ih * k > 90) k = 90 / ih;
      vita2d_draw_texture_tint_scale(img, tx, 190 + (90 - ih * k) / 2 + (1 - e1) * 26, k, k, fade(ST_WHITE, e1));
    }
    st_text_big(tx, 334 + (1 - e2) * 26, 52, fade(ST_WHITE, e2), st_sys_name(Y.sys_k), 0, (int)(W - tx - 40));
    char d1[24], d2[24];
    st_dur(Y.sys_t, d1, sizeof(d1));
    st_dur(Y.total, d2, sizeof(d2));
    snprintf(b, sizeof(b), L("%s sur %s de jeu cette année"), d1, d2);
    st_text(ST_REG, tx, 376 + (1 - e3) * 26, FS_SECTION, fade(soft, e3), b, 0, (int)(W - tx - 40));
    break;
  }
  case 4: {
    float e = rc_e(0, 0.7f), e2 = rc_e(0.2f, 0.7f), e3 = rc_e(1.2f, 0.7f), ec = rc_e(1.0f, 0.7f);
    struct tm m0, m1;
    st_tm(Y.longest_start, &m0);
    st_tm(Y.longest_start + Y.longest, &m1);
    static const char *months[12] = {"janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre",
                                     "octobre", "novembre", "décembre"};
    snprintf(b2, sizeof(b2), "%d %s %d", m0.tm_mday, L(months[m0.tm_mon]), m0.tm_year + 1900);
    char h0[8], h1[8], line[128];
    snprintf(h0, sizeof(h0), "%02d:%02d", m0.tm_hour, m0.tm_min);
    snprintf(h1, sizeof(h1), "%02d:%02d", m1.tm_hour, m1.tm_min);
    snprintf(line, sizeof(line), L("%s, de %s à %s"), b2, h0, h1);
    st_dur((long long)(Y.longest * rc_e(0.25f, 1.3f)), b, sizeof(b));
    if (Y.longest_g) { /* jaquette a gauche, textes en bloc a droite, l'ensemble centre a l'ecran */
      char fin[64];
      st_dur(Y.longest, fin, sizeof(fin)); /* largeur prise sur la duree finale : le bloc ne bouge pas pendant le compte */
      float tw = spaced(ST_REG, 0, 0, FS_SMALL, 0, "TA PLUS LONGUE SESSION", SPACING, 0), w2;
      if ((w2 = st_big_w(84, fin)) > tw) tw = w2;
      if ((w2 = text_w(ST_SEMI, st_fs(30), L(Y.longest_g->title))) > tw) tw = w2;
      if ((w2 = text_w(ST_REG, st_fs(21), line)) > tw) tw = w2;
      if (tw > 530) tw = 530;
      float rx, ry, rw, rh;
      thumb_rect(Y.longest_g, 0, 0, 250, 230, &rx, &ry, &rw, &rh);
      float left = cx - (rw + 32 + tw) / 2, tx = left + rw + 32;
      draw_thumb(Y.longest_g, left + rw / 2, 158 + (1 - ec) * 26, 250, 230, ec);
      spaced(ST_REG, (int)tx, (int)(190 + (1 - e) * 26), FS_SMALL, fade(kick, e), "TA PLUS LONGUE SESSION", SPACING, 1);
      st_text_big(tx, 274 + (1 - e2) * 26, 84, fade(ST_WHITE, e2), b, 0, 530);
      st_text(ST_SEMI, tx, 334 + (1 - e3) * 26, 30, fade(ST_WHITE, e3), Y.longest_g->title, 0, 530);
      st_text(ST_REG, tx, 374 + (1 - e3) * 26, 21, fade(soft, e3), line, 0, 530);
    } else {
      int w = spaced(ST_REG, 0, 0, FS_SMALL, 0, "TA PLUS LONGUE SESSION", SPACING, 0);
      spaced(ST_REG, (int)(cx - w / 2), (int)(150 + (1 - e) * 26), FS_SMALL, fade(kick, e), "TA PLUS LONGUE SESSION", SPACING, 1);
      st_text_big(cx, 268 + (1 - e2) * 26, 96, fade(ST_WHITE, e2), b, 1, 0);
      st_text(ST_REG, cx, 360 + (1 - e3) * 26, FS_BODY, fade(soft, e3), line, 1, 0);
    }
    break;
  }
  case 5: {
    float e = rc_e(0, 0.6f);
    snprintf(b, sizeof(b), L("TON TOP %d"), Y.ntop);
    int w = spaced(ST_REG, 0, 0, FS_SMALL, 0, b, SPACING, 0);
    spaced(ST_REG, (int)(cx - w / 2), 70, FS_SMALL, fade(kick, e), b, SPACING, 1);
    float base = 470;
    static const float full_h[5] = {200, 150, 110, 95, 80};
    static const int slot[5] = {0, -1, 1, -2, 2};
    static vita2d_texture *step_img[5];
    static int step_tried;
    if (!step_tried) { /* marches dessinees par l'utilisateur : assets/stats/podium_1.png .. podium_5.png */
      step_tried = 1;
      for (int i = 0; i < 5; ++i) {
        char pth[64];
        snprintf(pth, sizeof(pth), "app0:assets/stats/podium_%d.png", i + 1);
        step_img[i] = vita2d_load_PNG_file(pth);
      }
    }
    for (int r = 0; r < Y.ntop; ++r) {
      float px = cx + slot[r] * 166, h = full_h[r] * rc_e(0.1f, 0.6f);
      int m = 2 - r;
      float top = base - h;
      vita2d_texture *si = step_img[r];
      if (si) { /* image a la taille de la marche (150 x hauteur), qui sort du bas */
        float iw = vita2d_texture_get_width(si), ih = vita2d_texture_get_height(si);
        vita2d_set_clip_rectangle((int)(px - 75), (int)top, (int)(px + 75), (int)base + 1);
        vita2d_enable_clipping();
        vita2d_draw_texture_scale(si, px - 75, base - full_h[r], 150 / iw, full_h[r] / ih);
        vita2d_disable_clipping();
      } else if (r < 3) metal_rr(px - 75, top, 150, h, 12, m, 1);
      else rr_grad(px - 75, top, 150, h, 12, C(0x3C, 0x5C, 0x8E, 255), C(0x1D, 0x34, 0x59, 255), 0, 0, 1);
      if (!si && r < 3 && h > 30) { /* reflet qui passe sur le metal */
        float ph = fmodf(t / 2.6f + r * 0.2f, 1.0f), bx = px - 75 + (ph * 2.4f - 0.7f) * 150;
        vita2d_set_clip_rectangle((int)(px - 75), (int)top, (int)(px + 75), (int)base);
        vita2d_enable_clipping();
        grad2(bx - 40, top, 40, h, C(255, 255, 255, 0), C(255, 255, 255, 90), 1);
        grad2(bx, top, 40, h, C(255, 255, 255, 90), C(255, 255, 255, 0), 1);
        vita2d_disable_clipping();
      }
      if (h > 40 && !si) { /* rang dans une pastille (une image de marche a deja le sien) */
        snprintf(b, sizeof(b), "%d", r + 1);
        if (r < 3) {
          metal_rr(px - 20, top + 12, 40, 40, 20, m, 1);
          round_outline_t(px - 20, top + 12, 40, 40, 20, 2, C(255, 255, 255, 170));
          disc(px, top + 32, 14, with_alpha(METAL_TEXT[m], 40));
          st_text_big(px, top + 43, 28, METAL_TEXT[m], b, 1, 0);
        } else st_text_big(px, top + 36, 30, C(0xA9, 0xC3, 0xE8, 255), b, 1, 0);
      }
      float st0 = 0.7f + (Y.ntop - 1 - r) * 0.52f, d = rc_b(st0, 0.7f);
      float a = t < st0 ? 0 : (t - st0) * 4 > 1 ? 1 : (t - st0) * 4;
      float cs = r == 0 ? 110 : 88, dy = -(1 - d) * 260;
      if (a > 0.01f) {
        st_dur(Y.top_t[r], b2, sizeof(b2));
        if (r < 3) { /* titre et temps sur la marche, la jaquette posee dessus */
          draw_thumb(Y.top_g[r], px, base - full_h[r] - 10 - cs + dy, cs + 30, cs, a);
          if (h > 90) {
            st_text(ST_SEMI, px, top + 76, 14, fade(METAL_TEXT[m], a), Y.top_g[r]->title, 1, 136);
            st_text(ST_SEMI, px, top + 96, 13, fade(with_alpha(METAL_TEXT[m], 200), a), b2, 1, 0);
          }
        } else {
          draw_thumb(Y.top_g[r], px, base - full_h[r] - 44 - cs + dy, cs + 30, cs, a);
          st_text(ST_SEMI, px, base - full_h[r] - 26 + dy, 14, fade(ST_WHITE, a), Y.top_g[r]->title, 1, 156);
          st_text(ST_REG, px, base - full_h[r] - 9 + dy, 13, fade(soft, a), b2, 1, 0);
        }
      }
    }
    break;
  }
  default: {
    float e = rc_e(0, 0.7f), s = rc_b(0.3f, 0.8f), e2 = rc_e(0.9f, 0.7f), e3 = rc_e(1.4f, 0.7f);
    snprintf(b, sizeof(b), L("%d, C'ÉTAIT"), Y.y);
    int w = spaced(ST_REG, 0, 0, FS_SMALL, 0, b, SPACING, 0);
    spaced(ST_REG, (int)(cx - w / 2), (int)(150 + (1 - e) * 26), FS_SMALL, fade(kick, e), b, SPACING, 1);
    if (s > 0.01f) st_text_big(cx, 240 + (1 - s) * 40, 60, fade(ST_GOLD, s * 2 > 1 ? 1 : s * 2), "Une sacrée année !", 1, (int)W - 60);
    /* pastilles */
    int ic[4], nc = 0;
    char lab[4][64];
    ic[nc] = SI_HORLOGE;
    st_dur(Y.total, lab[nc++], 64);
    if (Y.ntop) {
      ic[nc] = SI_TROPHEE;
      snprintf(lab[nc++], 64, "%s", Y.top_g[0]->title);
    }
    if (Y.sys_k >= 0) {
      ic[nc] = SI_DISQUE;
      snprintf(lab[nc++], 64, "%s", st_sys_name(Y.sys_k));
    }
    ic[nc] = SI_PILE;
    snprintf(lab[nc++], 64, L(Y.games == 1 ? "%d jeu" : "%d jeux"), Y.games);
    float cwid[4], sum = 0;
    for (int i = 0; i < nc; ++i) {
      cwid[i] = text_w(ST_REG, st_fs(15), lab[i]) + 56.0f;
      if (cwid[i] > 230) cwid[i] = 230;
      sum += cwid[i];
    }
    float xx = cx - (sum + (nc - 1) * 12) / 2, dy = (1 - e2) * 26;
    for (int i = 0; i < nc; ++i) {
      round_rect(xx, 278 + dy, cwid[i], 38, 19, C(255, 255, 255, (int)(26 * e2)));
      round_outline(xx, 278 + dy, cwid[i], 38, 19, C(255, 255, 255, (int)(56 * e2)));
      si_draw(ic[i], xx + 22, 297 + dy, 18, fade(ST_GOLD, e2));
      st_text(ST_REG, xx + 40, 303 + dy, 15, fade(ST_WHITE, e2), lab[i], 0, (int)cwid[i] - 52);
      xx += cwid[i] + 12;
    }
    snprintf(b, sizeof(b), L("Merci d'avoir joué avec Area Play. Rendez-vous en %d !"), Y.y + 1);
    st_text(ST_REG, cx, 372 + (1 - e3) * 26, FS_SECTION, fade(soft, e3), b, 1, (int)W - 60);
    st_text(ST_REG, cx, 404 + (1 - e3) * 26, FS_BODY, fade(C(255, 255, 255, 140), e3), "Tu retrouves ce bilan dans Stats", 1, 0);
    break;
  }
  }
  /* progression et aides */
  for (int i = 0; i < n; ++i) {
    int on = i == rc_page;
    float ww = on ? 26 : 9, dx = cx - (n * 17 + 17) / 2.0f + i * 17 + (i > rc_page ? 17 : 0);
    round_rect(dx, 20, ww, 9, 4.5f, on ? C(0xF2, 0xC9, 0x4C, 255) : C(255, 255, 255, 71));
  }
  const char *h = rc_page == n - 1 ? (rc_page > 0 ? "L Précédent;X Fermer" : "X Fermer")
                                   : (rc_page > 0 ? "L Précédent;X Suivant;O Fermer" : "X Suivant;O Fermer");
  int hw = draw_hints(0, -100, FS_BODY, 0, h);
  draw_hints((int)(cx - hw / 2), 524, FS_BODY, C(255, 255, 255, 204), h);
}
