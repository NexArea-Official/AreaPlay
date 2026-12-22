/* Area Play - Images SteamGridDB (vue Vitrine, fenetre Images SteamGridDB). Partie de main.c (incluse par lui, ne pas compiler seule). */
/* ======================================================================
 *  SteamGridDB : banniere, logo et jaquette verticale de chaque jeu, avec la cle personnelle de
 *  l'utilisateur (Reglages > Bibliotheque > SteamGridDB). Images fixes PNG / JPEG seulement.
 *  Fichiers : ux0:data/AreaPlay/sgdb/<cle du jeu>.grid / .hero / .logo (image), .id (jeu SteamGridDB),
 *  .none (aucun jeu trouve). Un fil telecharge et decode ; l'affichage ne fait que dessiner.
 * ====================================================================== */

#define SG_DIR DATA_DIR "/sgdb"
#define SG_API "https://www.steamgriddb.com/api/v2"
#define SG_N 200         /* jeux gardes en memoire (jaquettes : environ 85 Ko chacune, en memoire principale) */
#define SG_BUF (12 << 20) /* tampon de telechargement : 12 Mo (certaines bannieres PNG depassent 6 Mo) */
enum { SGT_GRID = 0, SGT_HERO, SGT_LOGO };
static const char *sg_ext[3] = {".grid", ".hero", ".logo"};

typedef struct {
  Game *g;
  char base[64];               /* chemin sans extension */
  vita2d_texture *tex[3];
  float fade[3];               /* apparition en fondu de chaque image (fil principal) */
  volatile int st[3];          /* 0 a lire, 1 en cours, 2 fini (tex NULL : pas d'image), 3 pas demandee,
                                  4 pas encore telechargee, 5 originale a reduire d'abord */
  volatile int busy;           /* un fil lit ce jeu (bits : 1 jaquettes, 2 bannieres) : ne pas le remplacer */
  int prio;                    /* distance a la selection (jaquettes : les plus proches d'abord) */
  volatile int has_tint;
  unsigned int tint;           /* couleur dominante de la banniere (fond de la Vitrine) */
  unsigned seen;
  unsigned hseen;              /* derniere image ou la banniere / le logo ont ete demandes */
} SgEnt;
static SgEnt sg_ent[SG_N];
static Game *volatile sg_focus; /* jeu choisi : traite en premier */
static volatile int sg_bad_key;  /* cle refusee (401 / 403) : plus d'appel jusqu'a la prochaine cle */
static SceUID sg_thread = -1; /* telechargements et reductions */
static unsigned char *sg_buf;
static volatile int sg_net; /* 1 = reseau pret (net_start appele par le fil principal) */
static volatile int sg_ready; /* liste des images lue (par le fil de telechargement, au demarrage) */

static const char *sg_key(void) {
  const char *k = custom_get("sgdb:key");
  return k ? k : "";
}
static int sg_has_key(void) { return sg_key()[0] != 0; }

static unsigned sg_hash_of(const Game *g) {
  unsigned x = 2166136261u;
  for (const char *s = g->id; *s; ++s) x = (x ^ (unsigned char)*s) * 16777619u;
  return (x ^ (unsigned)g->kind) * 16777619u;
}
static void sg_base_of(const Game *g, char *out, int n) { snprintf(out, n, SG_DIR "/%08x", sg_hash_of(g)); }

/* ---- Images presentes sur la carte (liste lue une fois, completee a chaque telechargement) ----
 * L'affichage sait tout de suite qu'une image va arriver : pas d'affichage par defaut qui change ensuite. */
#define SGH_N 8192
static volatile unsigned sg_have_tab[7][SGH_N]; /* 0-2 images sur la carte, 3 jeu introuvable, 4-6 image absente du site */
#define SGH_NONE 3
#define SGH_FAIL 4
static volatile int sg_dl_done; /* jeux traites par le telechargement en arriere-plan */
static int sg_have(int t, unsigned x);
static void sg_have_add(int t, unsigned x) {
  x |= 1u; /* 0 = case vide */
  if (sg_have(t, x)) return;
  for (unsigned i = x & (SGH_N - 1), k = 0; k < SGH_N; ++k, i = (i + 1) & (SGH_N - 1)) {
    if (sg_have_tab[t][i] <= 2) { /* vide (0) ou retiree (2) */
      sg_have_tab[t][i] = x;
      return;
    }
  }
}
static int sg_have(int t, unsigned x) {
  x |= 1u;
  for (unsigned i = x & (SGH_N - 1), k = 0; k < SGH_N; ++k, i = (i + 1) & (SGH_N - 1)) {
    if (sg_have_tab[t][i] == x) return 1;
    if (!sg_have_tab[t][i]) return 0;
  }
  return 0;
}
static void sg_have_del(int t, unsigned x) {
  x |= 1u;
  for (unsigned i = x & (SGH_N - 1), k = 0; k < SGH_N; ++k, i = (i + 1) & (SGH_N - 1)) {
    if (sg_have_tab[t][i] == x) {
      sg_have_tab[t][i] = 2;
      return;
    }
    if (!sg_have_tab[t][i]) return;
  }
}
static unsigned sg_x_of(const char *base) { return (unsigned)strtoul(strrchr(base, '/') + 1, NULL, 16); }
static void sg_index_load(void) {
  SceUID d = sceIoDopen(SG_DIR);
  if (d < 0) return;
  SceIoDirent de;
  while (sceIoDread(d, &de) > 0) {
    const char *nm = de.d_name;
    if (strlen(nm) != 13 || nm[8] != '.') continue;
    unsigned x = (unsigned)strtoul(nm, NULL, 16);
    for (int t = 0; t < 3; ++t)
      if (!strcmp(nm + 8, sg_ext[t])) sg_have_add(t, x);
    if (!strcmp(nm + 8, ".none")) sg_have_add(SGH_NONE, x);
  }
  sceIoDclose(d);
}
/* copies de la version de test precedente (cache/sg*.raw) : remplacees par les images reduites */
static void sg_old_cache_clean(void) {
  SceUID d = sceIoDopen(CC_DIR);
  if (d < 0) return;
  SceIoDirent de;
  char p[128];
  while (sceIoDread(d, &de) > 0)
    if (de.d_name[0] == 's' && de.d_name[1] == 'g' && strstr(de.d_name, ".raw")) {
      snprintf(p, sizeof(p), CC_DIR "/%s", de.d_name);
      sceIoRemove(p);
    }
  sceIoDclose(d);
}

/* Journal SteamGridDB (ux0:data/AreaPlay/log.txt), lignes "sgdb ..." */
static void sg_log(const char *fmt, ...) {
  char l[200];
  int n = snprintf(l, sizeof(l), "sgdb %u ", g_frame);
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(l + n, sizeof(l) - n, fmt, ap);
  va_end(ap);
  log_line(l);
}
static const char *sg_tn[3] = {"jaquette", "banniere", "logo"};

static int sg_file_exists(const char *p) {
  SceIoStat st;
  return sceIoGetstat(p, &st) >= 0;
}
static int sg_read_file(const char *p, unsigned char *buf, int cap) {
  SceUID f = sceIoOpen(p, SCE_O_RDONLY, 0);
  if (f < 0) return -1;
  int n = sceIoRead(f, buf, cap);
  sceIoClose(f);
  return n;
}
static int sg_write_file(const char *p, const void *b, int n) {
  sceIoMkdir(SG_DIR, 0777);
  char tmp[96];
  snprintf(tmp, sizeof(tmp), "%s.tmp", p);
  SceUID f = sceIoOpen(tmp, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (f < 0) return 0;
  int w = sceIoWrite(f, b, n);
  sceIoClose(f);
  if (w != n) {
    sceIoRemove(tmp);
    return 0;
  }
  sceIoRemove(p);
  return sceIoRename(tmp, p) >= 0;
}

/* ---- HTTP avec la cle (en-tete Authorization) ---- */
static size_t sg_curl_write(char *p, size_t sz, size_t n, void *ud) { /* sans http_sink (utilise par les autres fils) */
  CurlDst *d = (CurlDst *)ud;
  size_t t = sz * n, room = (size_t)(d->cap - d->len);
  if (t > room) return 0; /* trop grand : abandon */
  memcpy(d->buf + d->len, p, t);
  d->len += (int)t;
  return t;
}
static int sg_http(const char *url, int auth, int *len) {
  *len = 0;
  CURL *c = curl_easy_init();
  if (!c) return -1;
  CurlDst d = {sg_buf, SG_BUF - 1, 0};
  struct curl_slist *hd = NULL;
  char h[96];
  if (auth) {
    snprintf(h, sizeof(h), "Authorization: Bearer %s", sg_key());
    hd = curl_slist_append(hd, h);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hd);
  }
  curl_easy_setopt(c, CURLOPT_URL, url);
  curl_easy_setopt(c, CURLOPT_USERAGENT, VF_DATA_NAME "/2.2");
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
  curl_easy_setopt(c, CURLOPT_CAINFO, "app0:assets/cacert.pem");
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, sg_curl_write);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &d);
  CURLcode r = curl_easy_perform(c);
  long status = 0;
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
  curl_easy_cleanup(c);
  if (hd) curl_slist_free_all(hd);
  if (r != CURLE_OK) return -1;
  if (auth && (status == 401 || status == 403)) sg_bad_key = 1;
  if (status == 200) {
    *len = d.len;
    sg_buf[d.len] = 0;
  }
  return (int)status;
}

/* ---- Lecture du JSON (juste ce qu'il faut) ---- */
/* Copie la chaine qui suit "cle":" a partir de p (\/ -> /, \uXXXX -> UTF-8). Retourne la fin, ou NULL. */
static const char *sg_json_str(const char *p, const char *key, char *out, int n) {
  char k[24];
  snprintf(k, sizeof(k), "\"%s\":\"", key);
  const char *s = strstr(p, k);
  if (!s) return NULL;
  s += strlen(k);
  int o = 0;
  while (*s && *s != '"') {
    unsigned cp = (unsigned char)*s++;
    if (cp == '\\' && *s) {
      char e = *s++;
      if (e == 'u') {
        cp = 0;
        for (int i = 0; i < 4 && *s; ++i, ++s) cp = cp * 16 + (unsigned)hexv(*s);
      } else cp = e == 'n' ? ' ' : (unsigned char)e;
    }
    if (cp < 0x80) {
      if (o < n - 1) out[o++] = (char)cp;
    } else if (cp < 0x800) {
      if (o < n - 2) { out[o++] = (char)(0xC0 | (cp >> 6)); out[o++] = (char)(0x80 | (cp & 63)); }
    } else if (o < n - 3) {
      out[o++] = (char)(0xE0 | (cp >> 12)); out[o++] = (char)(0x80 | ((cp >> 6) & 63)); out[o++] = (char)(0x80 | (cp & 63));
    }
  }
  out[o] = 0;
  return s;
}
static long long sg_json_num(const char *p, const char *key, const char *lim) {
  char k[24];
  snprintf(k, sizeof(k), "\"%s\":", key);
  const char *s = strstr(p, k);
  if (!s || (lim && s > lim)) return -1;
  return strtoll(s + strlen(k), NULL, 10);
}

/* Nom cherche : le titre sans (Europe), [!]... */
static void sg_search_name(const char *t, char *out, int n) {
  int o = 0, depth = 0;
  for (const char *s = t; *s && o < n - 1; ++s) {
    if (*s == '(' || *s == '[') ++depth;
    else if ((*s == ')' || *s == ']') && depth > 0) --depth;
    else if (!depth) out[o++] = *s;
  }
  while (o > 0 && out[o - 1] == ' ') --o;
  out[o] = 0;
}
static int sg_url_ok(const char *u) { /* images que la Vita sait lire */
  return ends_with_ci(u, ".png") || ends_with_ci(u, ".jpg") || ends_with_ci(u, ".jpeg");
}

/* Identifiant SteamGridDB du jeu : lu dans .id, sinon cherche par le nom (0 = aucun). */
static int sg_game_id(const SgEnt *e, const Game *g) {
  char p[80], b[24];
  snprintf(p, sizeof(p), "%s.id", e->base);
  int n = sg_read_file(p, (unsigned char *)b, sizeof(b) - 1);
  if (n > 0) {
    b[n] = 0;
    return atoi(b);
  }
  snprintf(p, sizeof(p), "%s.none", e->base);
  if (sg_file_exists(p)) return 0;
  char q[80], qe[200], url[300];
  sg_search_name(g->title[0] ? g->title : g->name, q, sizeof(q));
  url_enc(q, qe, sizeof(qe));
  snprintf(url, sizeof(url), SG_API "/search/autocomplete/%s", qe);
  int len, st = sg_http(url, 1, &len);
  if (st != 200) return -1; /* reseau ou serveur : on reessaiera */
  long long id = sg_json_num((const char *)sg_buf, "id", NULL);
  if (id <= 0) {
    if (strstr((const char *)sg_buf, "\"success\":true")) { /* rien trouve : on ne recherche plus */
      sg_write_file(p, "", 0);
      sg_have_add(SGH_NONE, sg_x_of(e->base));
    }
    return 0;
  }
  snprintf(p, sizeof(p), "%s.id", e->base);
  snprintf(b, sizeof(b), "%lld", id);
  sg_write_file(p, b, (int)strlen(b));
  return (int)id;
}

static const char *sg_list_path(int t, int id, char *out, int n) {
  if (t == SGT_GRID) snprintf(out, n, SG_API "/grids/game/%d?dimensions=600x900,342x482,660x930&types=static&mimes=image/png,image/jpeg&nsfw=false", id);
  else if (t == SGT_HERO) snprintf(out, n, SG_API "/heroes/game/%d?types=static&mimes=image/png,image/jpeg&nsfw=false", id);
  else snprintf(out, n, SG_API "/logos/game/%d?types=static&mimes=image/png&nsfw=false", id);
  return out;
}

/* Telecharge la premiere image de la liste (la jaquette : sa miniature, assez grande pour la Vita). */
/* Largeur d'une image PNG ou JPEG d'apres son en-tete (0 : inconnue). */
static int sg_img_width(const unsigned char *b, int n) {
  if (n > 24 && b[0] == 0x89 && b[1] == 'P') return (b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19];
  if (n > 4 && b[0] == 0xFF && b[1] == 0xD8)
    for (int i = 2; i + 9 < n;) {
      if (b[i] != 0xFF) return 0;
      int m = b[i + 1], l = (b[i + 2] << 8) | b[i + 3];
      if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) return (b[i + 7] << 8) | b[i + 8];
      i += 2 + l;
    }
  return 0;
}
static int sg_max_w(int t);

static int sg_fetch(const SgEnt *e, int t, int id) {
  char url[300], img[200];
  if (sg_http(sg_list_path(t, id, url, sizeof(url)), 1, (int[]){0}) != 200) return -1;
  const char *p = (const char *)sg_buf;
  img[0] = 0;
  while ((p = sg_json_str(p, "url", img, sizeof(img))) != NULL)
    if (sg_url_ok(img)) break;
  if (!p || !img[0]) return 0;
  /* la miniature de la meme image (plus legere) si elle reste assez grande pour l'ecran */
  char th[200];
  int len = 0, ok = 0;
  if (sg_json_str(p, "thumb", th, sizeof(th)) && sg_url_ok(th) && sg_http(th, 0, &len) == 200 && len > 64) {
    int w = sg_img_width(sg_buf, len);
    ok = w >= sg_max_w(t);
  }
  if (!ok && (sg_http(img, 0, &len) != 200 || len < 64)) return -1;
  char path[80];
  snprintf(path, sizeof(path), "%s%s", e->base, sg_ext[t]);
  if (!sg_write_file(path, sg_buf, len)) return -1;
  sg_have_add(t, (unsigned)strtoul(strrchr(e->base, '/') + 1, NULL, 16));
  return 1;
}

/* Couleur dominante (teintes vives), assombrie pour le fond. */
static unsigned int sg_dominant_px(const unsigned int *px, int w, int h, int stride) {
  float bins[24] = {0}, sat[24] = {0};
  int step = w > 96 ? w / 48 : 1;
  for (int y = 0; y < h; y += step)
    for (int x = 0; x < w; x += step) {
      unsigned int c = px[y * stride + x];
      float r = (c & 255) / 255.0f, g = ((c >> 8) & 255) / 255.0f, b = ((c >> 16) & 255) / 255.0f;
      float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
      if (mx < 0.12f || d < 0.02f) continue;
      float s = d / mx, hh;
      if (mx == r) hh = fmodf((g - b) / d + 6.0f, 6.0f);
      else if (mx == g) hh = (b - r) / d + 2.0f;
      else hh = (r - g) / d + 4.0f;
      int k = (int)(hh * 4.0f);
      if (k < 0) k = 0;
      if (k > 23) k = 23;
      float wt = s * s * mx;
      bins[k] += wt;
      sat[k] += s * wt;
    }
  int best = 0;
  for (int k = 1; k < 24; ++k) if (bins[k] > bins[best]) best = k;
  if (bins[best] < 0.5f) return 0;
  float s = sat[best] / bins[best];
  if (s < 0.35f) s = 0.35f;
  if (s > 0.75f) s = 0.75f;
  float hh = (best + 0.5f) / 4.0f, v = 0.32f, c = v * s, x = c * (1 - fabsf(fmodf(hh, 2.0f) - 1)), m = v - c;
  float r = 0, g = 0, b = 0;
  int sx = (int)hh;
  if (sx == 0) { r = c; g = x; } else if (sx == 1) { r = x; g = c; } else if (sx == 2) { g = c; b = x; }
  else if (sx == 3) { g = x; b = c; } else if (sx == 4) { r = x; b = c; } else { r = c; b = x; }
  return C((int)((r + m) * 255), (int)((g + m) * 255), (int)((b + m) * 255), 255) | 1u; /* jamais 0 */
}

/* Taille gardee : celle de l'affichage (jaquette de la rangee, banniere de l'ecran, logo). */
static int sg_max_w(int t) { return t == SGT_GRID ? 120 : t == SGT_HERO ? 810 : 430; }
static int sg_max_h(int t) { return t == SGT_GRID ? 180 : t == SGT_HERO ? 280 : 160; }

/* ---- Images enregistrees deja reduites, pixels prets (en-tete SGR1 + largeur + hauteur) ----
 * L'image d'origine est remplacee : lecture en quelques ms, sans decodage, et fichier plus petit. */
#define SGR_MAGIC 0x31524753u /* "SGR1" */
#define SG_FIT(v, m) ((v) <= (m) * 106 / 100) /* tex_shrink laisse les images a moins de 5 % au-dessus */

/* Texture en memoire principale (82 Mo libres) plutot qu'en memoire video : la memoire video,
 * comptee par blocs de 256 Ko et morcelee, refusait des images alors qu'il en restait. */
static SceKernelMemBlockType sg_def_type; /* type d'origine de vita2d, releve au demarrage des fils */
static volatile int sg_type_lock;
static void sg_type_main(int on) { /* reglage partage par tous les fils : un seul a la fois */
  if (on) {
    while (__sync_lock_test_and_set(&sg_type_lock, 1)) sceKernelDelayThread(200);
    vita2d_texture_set_alloc_memblock_type(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE);
  } else {
    vita2d_texture_set_alloc_memblock_type(sg_def_type);
    __sync_lock_release(&sg_type_lock);
  }
}
static vita2d_texture *sg_tex_new(unsigned w, unsigned h) {
  sg_type_main(1);
  vita2d_texture *x = vita2d_create_empty_texture(w, h);
  sg_type_main(0);
  return x;
}
/* Version 2 : en-tete {SGR2, largeur, hauteur, format, teinte}, pixels en 16 bits (RGB565) pour la jaquette
 * et la banniere (opaques : moitie moins a lire), en RGBA pour le logo (transparence). */
#define SGR2_MAGIC 0x32524753u /* "SGR2" */
static int sg_raw_ver(const char *path) {
  unsigned m = 0;
  SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
  if (f < 0) return 0;
  sceIoRead(f, &m, 4);
  sceIoClose(f);
  return m == SGR2_MAGIC ? 2 : m == SGR_MAGIC ? 1 : 0;
}
static int sg_is_raw(const char *path) { return sg_raw_ver(path) != 0; }

/* Lit les pixels d'une image reduite (memoire normale, a liberer). fmt : 0 RGBA, 1 RGB565. */
static unsigned char *sg_raw_read(const char *path, int t, unsigned *w, unsigned *h, unsigned *fmt, unsigned *tint) {
  SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
  if (f < 0) return NULL;
  unsigned hd[5] = {0};
  unsigned char *buf = NULL;
  if (sceIoRead(f, hd, 12) == 12 && (hd[0] == SGR_MAGIC || (hd[0] == SGR2_MAGIC && sceIoRead(f, hd + 3, 8) == 8)) &&
      hd[1] > 0 && hd[2] > 0 && SG_FIT((int)hd[1], sg_max_w(t)) && SG_FIT((int)hd[2], sg_max_h(t)) && hd[3] <= 1) {
    int size = (int)(hd[1] * hd[2] * (hd[3] ? 2 : 4));
    buf = (unsigned char *)malloc(size);
    if (buf && sceIoRead(f, buf, size) != size) {
      free(buf);
      buf = NULL;
    }
    *w = hd[1];
    *h = hd[2];
    *fmt = hd[3];
    *tint = hd[0] == SGR2_MAGIC ? hd[4] : 0;
  }
  sceIoClose(f);
  return buf;
}

/* Fils d'affichage : image reduite -> texture (lue d'un coup en memoire normale, puis copiee :
 * lire directement dans la memoire de l'image, sans cache, etait tres lent). */
static vita2d_texture *sg_raw_load(const char *path, int t, unsigned *tint) {
  unsigned w, h, fmt;
  *tint = 0;
  unsigned char *buf = sg_raw_read(path, t, &w, &h, &fmt, tint);
  if (!buf) return NULL;
  sg_type_main(1);
  vita2d_texture *x = vita2d_create_empty_texture_format(w, h, fmt ? SCE_GXM_TEXTURE_FORMAT_U5U6U5_BGR : SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
  sg_type_main(0);
  if (x) {
    unsigned char *px = (unsigned char *)vita2d_texture_get_datap(x);
    int stride = (int)vita2d_texture_get_stride(x), row = (int)w * (fmt ? 2 : 4);
    if (stride == row) memcpy(px, buf, row * h);
    else
      for (unsigned y = 0; y < h; ++y) memcpy(px + y * stride, buf + y * row, row);
    if (!fmt && t == SGT_HERO && !*tint) *tint = sg_dominant_px((const unsigned int *)buf, w, h, w); /* ancienne version */
  }
  free(buf);
  return x;
}

/* Fil de telechargement (sg_buf) : enregistre des pixels RGBA reduits au format version 2. */
static int sg_raw_save2(const char *path, int t, const unsigned int *px, int w, int h) {
  int fmt = t != SGT_LOGO, size = w * h * (fmt ? 2 : 4);
  if (20 + size > SG_BUF) return 0;
  unsigned hd[5] = {SGR2_MAGIC, (unsigned)w, (unsigned)h, (unsigned)fmt, t == SGT_HERO ? sg_dominant_px(px, w, h, w) : 0};
  memcpy(sg_buf, hd, 20);
  if (fmt) {
    unsigned short *o = (unsigned short *)(sg_buf + 20);
    for (int i = 0; i < w * h; ++i) { /* A8B8G8R8 (rouge dans l'octet bas) -> B5 G6 R5 */
      unsigned c = px[i];
      o[i] = (unsigned short)((((c >> 16) & 0xF8) << 8) | (((c >> 8) & 0xFC) << 3) | ((c & 0xF8) >> 3));
    }
  } else
    memcpy(sg_buf + 20, px, size);
  return sg_write_file(path, sg_buf, 20 + size);
}

static unsigned int *sg_decode_buf(int n, int maxw, int maxh, int *ow, int *oh);
/* Fil de telechargement : met l'image au format reduit version 2 (une fois pour toutes). 1 si prete. */
static int sg_decode(const char *path, int t) {
  int ver = sg_raw_ver(path);
  if (ver == 2) return 1;
  if (ver == 1) { /* version 1 (RGBA) : convertie en version 2 */
    unsigned w, h, fmt, tint;
    unsigned char *b = sg_raw_read(path, t, &w, &h, &fmt, &tint);
    if (!b) return 0;
    int ok = sg_raw_save2(path, t, (const unsigned int *)b, w, h);
    free(b);
    return ok;
  }
  int n = sg_read_file(path, sg_buf, SG_BUF);
  if (n < 64) return 0;
  int nw, nh;
  unsigned int *small = sg_decode_buf(n, sg_max_w(t), sg_max_h(t), &nw, &nh);
  if (!small) return 0;
  int ok = sg_raw_save2(path, t, small, nw, nh);
  free(small);
  return ok;
}

/* Fil de telechargement : image PNG / JPEG de n octets dans sg_buf -> pixels RGBA reduits (memoire normale, a liberer). */
/* ---- JPEG decode directement avec libjpeg-turbo (licence BSD / IJG) : reduit des le decodage (1/2, 1/4...),
 * sortie RGBA en memoire normale, et message d'erreur dans le journal (le decodeur de vita2d refusait
 * certaines images sans rien dire). ---- */
#include <jpeglib.h>
#include <setjmp.h>
typedef struct {
  struct jpeg_error_mgr pub;
  jmp_buf jb;
} SgJpegErr;
static void sg_jpeg_exit(j_common_ptr ci) {
  longjmp(((SgJpegErr *)ci->err)->jb, 1);
}
static void sg_jpeg_quiet(j_common_ptr ci, int lvl) { (void)ci; (void)lvl; }
static unsigned int *sg_jpeg_decode(const unsigned char *b, int n, int maxw, int maxh, int *ow, int *oh) {
  struct jpeg_decompress_struct ci;
  SgJpegErr er;
  unsigned int *volatile out = NULL, *volatile small = NULL;
  ci.err = jpeg_std_error(&er.pub);
  er.pub.error_exit = sg_jpeg_exit;
  er.pub.emit_message = sg_jpeg_quiet;
  if (setjmp(er.jb)) {
    jpeg_destroy_decompress(&ci);
    free(out);
    free(small);
    return NULL;
  }
  jpeg_create_decompress(&ci);
  jpeg_mem_src(&ci, b, (unsigned long)n);
  jpeg_read_header(&ci, TRUE);
  float k = fminf(1.0f, fminf((float)maxw / ci.image_width, (float)maxh / ci.image_height));
  int num = (int)ceilf(k * 8.0f);
  ci.scale_num = num < 1 ? 1 : num > 8 ? 8 : num; /* decode deja reduit, juste au-dessus de la taille voulue */
  ci.scale_denom = 8;
  ci.out_color_space = JCS_EXT_RGBA;
  jpeg_start_decompress(&ci);
  int w = ci.output_width, h = ci.output_height;
  out = (unsigned int *)malloc((size_t)w * h * 4);
  if (!out) {
    sg_log("JPEG : pas assez de memoire (%dx%d)", w, h);
    jpeg_destroy_decompress(&ci);
    return NULL;
  }
  while (ci.output_scanline < ci.output_height) {
    JSAMPROW row = (JSAMPROW)(out + ci.output_scanline * w);
    jpeg_read_scanlines(&ci, &row, 1);
  }
  jpeg_finish_decompress(&ci);
  jpeg_destroy_decompress(&ci);
  float k2 = fminf(1.0f, fminf((float)maxw / w, (float)maxh / h));
  int nw = (int)(w * k2 + 0.5f), nh = (int)(h * k2 + 0.5f);
  if (nw < 1) nw = 1;
  if (nh < 1) nh = 1;
  if (nw == w && nh == h) {
    small = out;
    out = NULL;
  } else {
    small = (unsigned int *)malloc((size_t)nw * nh * 4);
    if (small) box_resample(out, w, w, h, small, nw, nw, nh, 1);
  }
  free(out);
  *ow = nw;
  *oh = nh;
  return small;
}

static unsigned int *sg_decode_buf(int n, int maxw, int maxh, int *ow, int *oh) {
  if (n > 2 && sg_buf[0] == 0xFF && sg_buf[1] == 0xD8) {
    unsigned int *px = sg_jpeg_decode(sg_buf, n, maxw, maxh, ow, oh);
    if (!px) sg_log("image JPEG illisible (%d octets)", n);
    return px;
  }
  vita2d_texture *x = NULL;
  /* decodage en memoire video ; si elle refuse, en memoire principale */
  for (int pass = 0; pass < 2 && !x; ++pass) {
    if (pass) sg_type_main(1);
    if (sg_buf[0] == 0x89 && sg_buf[1] == 'P') x = vita2d_load_PNG_buffer(sg_buf);
    else if (sg_buf[0] == 0xFF && sg_buf[1] == 0xD8) x = vita2d_load_JPEG_buffer(sg_buf, (unsigned long)n);
    if (pass) sg_type_main(0);
  }
  if (!x) {
    sg_log("image illisible (%d octets, debut %02x %02x)", n, sg_buf[0], sg_buf[1]);
    return NULL;
  }
  int w = vita2d_texture_get_width(x), h = vita2d_texture_get_height(x);
  if (w > 4096 || h > 4096 || !vita2d_texture_get_datap(x)) {
    vita2d_free_texture(x);
    return NULL;
  }
  /* pixels sources : RGBA tels quels ; un JPEG (3 octets par pixel) est d'abord passe en RGBA dans sg_buf,
   * dont le fichier d'origine n'est plus utile une fois decode */
  const unsigned int *src = (const unsigned int *)vita2d_texture_get_datap(x);
  int sstride = vita2d_texture_get_stride(x) / 4;
  SceGxmTextureFormat fmt = vita2d_texture_get_format(x);
  if (fmt != SCE_GXM_TEXTURE_FORMAT_A8B8G8R8) {
    int bstride = vita2d_texture_get_stride(x);
    int gray = (unsigned)fmt == 0x7000u; /* JPEG en niveaux de gris (1 octet par pixel) */
    if ((fmt != SCE_GXM_TEXTURE_FORMAT_U8U8U8_BGR && !gray) || w * h * 4 > SG_BUF) {
      sg_log("format d'image non gere : %08x (%dx%d)", (unsigned)fmt, w, h);
      vita2d_free_texture(x);
      return NULL;
    }
    const unsigned char *b = (const unsigned char *)vita2d_texture_get_datap(x);
    unsigned int *o = (unsigned int *)sg_buf;
    for (int yy = 0; yy < h; ++yy)
      for (int xx = 0; xx < w; ++xx) {
        const unsigned char *p = b + yy * bstride + xx * (gray ? 1 : 3);
        o[yy * w + xx] = gray ? 0xFF000000u | (unsigned)p[0] * 0x010101u
                              : 0xFF000000u | ((unsigned)p[2] << 16) | ((unsigned)p[1] << 8) | p[0];
      }
    src = o;
    sstride = w;
  }
  /* reduite a la taille gardee, dans une memoire normale */
  float k = fminf(1.0f, fminf((float)maxw / w, (float)maxh / h));
  int nw = (int)(w * k + 0.5f), nh = (int)(h * k + 0.5f);
  if (nw < 1) nw = 1;
  if (nh < 1) nh = 1;
  unsigned int *small = (unsigned int *)malloc(nw * nh * 4);
  if (small) box_resample(src, sstride, w, h, small, nw, nw, nh, 0);
  vita2d_free_texture(x);
  *ow = nw;
  *oh = nh;
  return small;
}

/* Traite les images a faire d'un jeu. net = 0 : seulement celles deja sur la carte (rapide) ;
 * net = 1 : telecharge aussi celles qui manquent. Retourne 1 si quelque chose a ete fait. */
/* Fils d'affichage : lit une image deja reduite sur la carte (jamais de reseau ni de decodage ici). */
static void sg_show_load(SgEnt *e, int t) {
  char path[80];
  snprintf(path, sizeof(path), "%s%s", e->base, sg_ext[t]);
  unsigned x = sg_x_of(e->base);
  if (!sg_have(t, x)) { /* pas encore telechargee : le fil de telechargement s'en occupe */
    e->st[t] = 4;
    return;
  }
  unsigned tint;
  vita2d_texture *tx = sg_raw_load(path, t, &tint);
  if (!tx) {
    int raw = sg_is_raw(path);
    if (raw) sg_log("%s [%s] : image non affichable", sg_tn[t], e->g ? e->g->name : "?");
    e->st[t] = raw ? 2 : 5;
    return;
  }
  if (t == SGT_HERO) {
    e->tint = tint;
    e->has_tint = 1;
  }
  e->tex[t] = tx;
  e->st[t] = 2;
}

/* Prend une entree pour un fil d'affichage (bit 1 ou 2) ; 0 si le fil principal l'a reprise entre-temps. */
static int sg_claim(SgEnt *e, Game *pg, int t, int bit) {
  __sync_fetch_and_or(&e->busy, bit);
  if (e->g != pg || e->st[t] != 0) {
    __sync_fetch_and_and(&e->busy, ~bit);
    return 0;
  }
  e->st[t] = 1;
  return 1;
}

/* Fil des jaquettes : celles proches de la selection d'abord. */
static int sg_grid_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  while (!sg_ready) sceKernelDelayThread(10 * 1000);
  for (;;) {
    SgEnt *e = NULL;
    for (int i = 0; i < SG_N; ++i) {
      SgEnt *c = &sg_ent[i];
      if (!c->g || c->st[SGT_GRID] != 0) continue;
      int fresh = g_frame - c->seen < 30, efresh = e && g_frame - e->seen < 30;
      if (!e || (fresh && !efresh) || (fresh == efresh && (fresh ? c->prio < e->prio : c->seen > e->seen))) e = c;
    }
    if (!e) {
      sceKernelDelayThread(8 * 1000);
      continue;
    }
    Game *pg = e->g;
    if (!sg_claim(e, pg, SGT_GRID, 1)) continue;
    sg_show_load(e, SGT_GRID);
    __sync_fetch_and_and(&e->busy, ~1);
  }
  return 0;
}

/* Fil des bannieres et logos : le jeu choisi seulement (puis ses voisins si on s'y arrete).
 * En defilement rapide, les jeux traverses sont sautes : seul celui ou l'on est compte. */
static int sg_hero_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  while (!sg_ready) sceKernelDelayThread(10 * 1000);
  for (;;) {
    SgEnt *e = NULL;
    int et = 0;
    for (int i = 0; i < SG_N; ++i) {
      SgEnt *c = &sg_ent[i];
      if (!c->g || g_frame - c->hseen > 2) continue; /* plus demande : saute */
      for (int t = SGT_HERO; t <= SGT_LOGO; ++t)
        if (c->st[t] == 0 && (!e || (c->g == sg_focus && e->g != sg_focus))) {
          e = c;
          et = t;
        }
    }
    if (!e) {
      sceKernelDelayThread(8 * 1000);
      continue;
    }
    Game *pg = e->g;
    if (!sg_claim(e, pg, et, 2)) continue;
    sg_show_load(e, et);
    __sync_fetch_and_and(&e->busy, ~2);
  }
  return 0;
}

/* ---- Fenetre Images SteamGridDB : liste, apercu, choix ---- */
#define PK_MAX 40
static int pk_open, pk_tab, pk_sel, pk_n;
static volatile int pk_state;   /* 1 recherche, 2 pret, 3 telechargement, -1 echec, -2 aucun jeu, -3 pas de cle */
static volatile int pk_req;     /* demande au fil : 1 liste, 2 appliquer, 3 apercu */
static volatile int pk_done;    /* fini (appliquer) : 1 ok, -1 echec */
static Game *pk_game;
static char pk_base[64];
static char pk_url[PK_MAX][160], pk_thumb[PK_MAX][160], pk_name[PK_MAX][72];
static int pk_gid[PK_MAX], pk_cur_id;
static vita2d_texture *volatile pk_tex[PK_MAX]; /* apercus (miniatures) de la liste */
static volatile int pk_ts[PK_MAX];               /* 0 a charger, 1 en cours, 2 fini */
static volatile int pk_gen;                       /* change avec la liste : les apercus en route sont jetes */
static int pk_first, pk_vis = 1;                  /* apercus visibles : pk_first .. pk_first + pk_vis - 1 */

static void pk_load_list(void) {
  int t = pk_tab, n = 0;
  char url[300], q[80], qe[200];
  if (!sg_has_key() || sg_bad_key) { pk_state = -3; return; }
  SgEnt tmp;
  snprintf(tmp.base, sizeof(tmp.base), "%s", pk_base);
  int len;
  if (t == 3) { /* jeux trouves pour ce nom */
    char p[80], b[24];
    snprintf(p, sizeof(p), "%s.id", pk_base);
    int k = sg_read_file(p, (unsigned char *)b, sizeof(b) - 1);
    pk_cur_id = k > 0 ? (b[k] = 0, atoi(b)) : 0;
    sg_search_name(pk_game->title[0] ? pk_game->title : pk_game->name, q, sizeof(q));
    url_enc(q, qe, sizeof(qe));
    snprintf(url, sizeof(url), SG_API "/search/autocomplete/%s", qe);
    if (sg_http(url, 1, &len) != 200) { pk_state = sg_bad_key ? -3 : -1; return; }
    const char *s = (const char *)sg_buf;
    while (n < PK_MAX && (s = strstr(s, "{\"id\":")) != NULL) {
      const char *end = strchr(s + 1, '}');
      pk_gid[n] = atoi(s + 6);
      char nm[64];
      if (!sg_json_str(s, "name", nm, sizeof(nm))) break;
      long long rd = sg_json_num(s, "release_date", end);
      if (rd > 0) {
        time_t tt = (time_t)rd;
        struct tm *tm = gmtime(&tt);
        snprintf(pk_name[n], sizeof(pk_name[n]), "%s (%d)", nm, tm ? tm->tm_year + 1900 : 0);
      } else snprintf(pk_name[n], sizeof(pk_name[n]), "%s", nm);
      ++n;
      s += 6;
    }
    pk_n = n;
    pk_sel = 0;
    for (int i = 0; i < n; ++i) if (pk_gid[i] == pk_cur_id) pk_sel = i;
    pk_state = 2;
    return;
  }
  int id = sg_game_id(&tmp, pk_game);
  pk_cur_id = id;
  if (id <= 0) { pk_state = sg_bad_key ? -3 : -2; return; }
  if (sg_http(sg_list_path(t, id, url, sizeof(url)), 1, &len) != 200) { pk_state = sg_bad_key ? -3 : -1; return; }
  const char *s = (const char *)sg_buf;
  while (n < PK_MAX && (s = strstr(s, "{\"id\":")) != NULL) {
    char u[160], th[160];
    const char *e1 = sg_json_str(s, "url", u, sizeof(u));
    if (!e1) break;
    if (!sg_json_str(s, "thumb", th, sizeof(th)) || !sg_url_ok(th)) snprintf(th, sizeof(th), "%s", u);
    if (sg_url_ok(u)) {
      snprintf(pk_url[n], sizeof(pk_url[n]), "%s", u);
      snprintf(pk_thumb[n], sizeof(pk_thumb[n]), "%s", th);
      ++n;
    }
    s = e1;
  }
  pk_n = n;
  pk_sel = 0;
  pk_state = 2;
}

/* Charge les apercus visibles qui manquent (et le suivant / precedent). */
static void pk_load_previews(void) {
  int gen = pk_gen, tab = pk_tab;
  for (int i = pk_first - 1; i <= pk_first + pk_vis; ++i) {
    if (gen != pk_gen) return;
    if (i < 0 || i >= pk_n || pk_ts[i] != 0) continue;
    pk_ts[i] = 1;
    int len;
    vita2d_texture *x = NULL;
    int st = sg_http(pk_thumb[i], 0, &len);
    if (st == 200 && len > 64) { /* meme decodage que les images gardees : tous formats, memoire principale */
      int w, h;
      unsigned int *px = sg_decode_buf(len, tab == SGT_GRID ? 150 : tab == SGT_HERO ? 340 : 250, tab == SGT_GRID ? 225 : tab == SGT_HERO ? 120 : 110, &w, &h);
      if (px && (x = sg_tex_new(w, h))) {
        unsigned char *d = (unsigned char *)vita2d_texture_get_datap(x);
        int stride = (int)vita2d_texture_get_stride(x);
        for (int y = 0; y < h; ++y) memcpy(d + y * stride, px + y * w, w * 4);
      }
      free(px);
    }
    if (gen != pk_gen) { /* liste changee entre-temps : jamais affiche */
      if (x) vita2d_free_texture(x);
      return;
    }
    pk_tex[i] = x;
    pk_ts[i] = 2;
  }
}

static void pk_apply(void) {
  int i = pk_sel, ok = 0, len;
  char p[80];
  if (pk_tab == 3) { /* autre jeu : ses images remplacent les anciennes */
    char b[24];
    for (int t = 0; t < 3; ++t) {
      snprintf(p, sizeof(p), "%s%s", pk_base, sg_ext[t]);
      sceIoRemove(p);
    }
    snprintf(p, sizeof(p), "%s.none", pk_base);
    sceIoRemove(p);
    for (int t = 0; t < 7; ++t) sg_have_del(t, sg_x_of(pk_base));
    snprintf(p, sizeof(p), "%s.id", pk_base);
    snprintf(b, sizeof(b), "%d", pk_gid[i]);
    ok = sg_write_file(p, b, (int)strlen(b));
    pk_cur_id = pk_gid[i];
  } else if (sg_http(pk_url[i], 0, &len) == 200 && len > 64) {
    snprintf(p, sizeof(p), "%s%s", pk_base, sg_ext[pk_tab]);
    ok = sg_write_file(p, sg_buf, len);
    if (ok) sg_have_add(pk_tab, (unsigned)strtoul(strrchr(pk_base, '/') + 1, NULL, 16));
  }
  pk_state = 2;
  pk_done = ok ? 1 : -1;
}

/* Telecharge les images voulues d'un jeu, puis les reduit tout de suite. Retourne 1 si le reseau a servi. */
static unsigned sg_now(void) { return (unsigned)(sceKernelGetProcessTimeWide() / 1000); }
static volatile unsigned sg_net_pause; /* pas de telechargement avant ce moment (ms) */
static int sg_dl_game(SgEnt *tmp, Game *gc, const int want[3]) {
  unsigned x = sg_x_of(tmp->base);
  if (sg_have(SGH_NONE, x)) return 0;
  int need = 0;
  for (int t = 0; t < 3; ++t) need |= want[t] && !sg_have(t, x) && !sg_have(SGH_FAIL + t, x);
  if (!need) return 0;
  int id = sg_game_id(tmp, gc);
  if (id < 0) { /* reseau indisponible : pause de 20 s, rien n'est marque (on reessaiera) */
    sg_net_pause = sg_now() + 20000;
    sg_log("reseau indisponible ([%s]) : nouvel essai dans 20 s", gc->name);
    return 1;
  }
  for (int t = 0; t < 3 && id > 0; ++t) {
    if (!want[t] || sg_have(t, x) || sg_have(SGH_FAIL + t, x)) continue;
    int r = sg_fetch(tmp, t, id);
    if (r > 0) {
      char p[80];
      snprintf(p, sizeof(p), "%s%s", tmp->base, sg_ext[t]);
      if (!sg_decode(p, t)) sg_log("%s [%s] : image telechargee illisible", sg_tn[t], gc->name);
    } else if (r == 0)
      sg_have_add(SGH_FAIL + t, x); /* le site n'a pas d'image de ce type : plus redemandee jusqu'au redemarrage */
    else {
      sg_net_pause = sg_now() + 20000;
      sg_log("%s [%s] : telechargement interrompu, nouvel essai dans 20 s", sg_tn[t], gc->name);
      break;
    }
  }
  return 1;
}

static int sg_worker(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  sg_index_load(); /* ici plutot qu'au demarrage : l'appli s'affiche sans attendre la carte */
  sg_ready = 1;
  unsigned t_start = sg_now();
  for (;;) {
    if (pk_req) {
      int r = pk_req;
      pk_req = 0;
      if (r == 1) pk_load_list();
      else if (r == 2) pk_apply();
      else if (r == 3) pk_load_previews();
      continue;
    }
    int done = 0;
    /* 1. images affichees qui attendent d'etre reduites (jeu choisi d'abord) */
    {
      SgEnt *e = NULL;
      int et = 0;
      for (int i = 0; i < SG_N; ++i)
        for (int t = 0; t < 3; ++t)
          if (sg_ent[i].g && sg_ent[i].st[t] == 5 && (!e || sg_ent[i].g == sg_focus)) {
            e = &sg_ent[i];
            et = t;
          }
      if (e) {
        char base[64], path[80];
        snprintf(base, sizeof(base), "%s", e->base);
        snprintf(path, sizeof(path), "%s%s", base, sg_ext[et]);
        int ok = sg_decode(path, et);
        if (!strcmp(e->base, base) && e->st[et] == 5) e->st[et] = ok ? 0 : 2; /* relue par le fil d'affichage */
        done = 1;
      }
    }
    /* 2. images affichees pas encore telechargees (jeu choisi d'abord) */
    if (!done && sg_net && sg_has_key() && !sg_bad_key && (int)(sg_now() - sg_net_pause) >= 0) {
      SgEnt *e = NULL;
      for (int i = 0; i < SG_N; ++i) {
        SgEnt *c = &sg_ent[i];
        if (!c->g || g_frame - c->seen > 30) continue;
        unsigned x = sg_x_of(c->base);
        if (sg_have(SGH_NONE, x)) continue;
        int need = 0;
        for (int t = 0; t < 3; ++t) need |= c->st[t] == 4 && !sg_have(t, x) && !sg_have(SGH_FAIL + t, x);
        if (need && (!e || c->g == sg_focus || (e->g != sg_focus && c->prio < e->prio))) e = c;
      }
      if (e) {
        Game gc = *e->g; /* copies : l'entree peut etre reprise pendant le telechargement */
        SgEnt tmp;
        memset(&tmp, 0, sizeof(tmp));
        snprintf(tmp.base, sizeof(tmp.base), "%s", e->base);
        int want[3];
        for (int t = 0; t < 3; ++t) want[t] = e->st[t] == 4;
        sg_dl_game(&tmp, &gc, want);
        done = 1;
      }
    }
    /* rien a afficher : le cache des images deja telechargees est prepare, un jeu a la fois */
    static int pre_i, pre_end;
    int idle_ok = sg_now() - t_start > 20000; /* travail de fond (reductions, tous les jeux) : pas pendant le demarrage */
    if (!done && !pre_end && sg_has_key() && idle_ok) {
      if (!pre_i) sg_old_cache_clean();
      if (pre_i >= app_n) pre_end = 1;
      else {
        Game *pg = &all_apps[pre_i++];
        char base[64], path[80];
        unsigned x = sg_hash_of(pg);
        snprintf(base, sizeof(base), SG_DIR "/%08x", x);
        for (int t = 0; t < 3; ++t) { /* images d'origine deja telechargees : reduites une fois pour toutes */
          if (!sg_have(t, x)) continue;
          snprintf(path, sizeof(path), "%s%s", base, sg_ext[t]);
          if (sg_raw_ver(path) == 2) continue;
          sg_decode(path, t); /* jamais affichee : seulement mise au format version 2 */
        }
        done = 1;
      }
    }
    /* puis, avec le Wi-Fi : images de tous les jeux telechargees en arriere-plan, un jeu a la fois */
    static int dl_i, dl_round;
    if (!done && idle_ok && pre_end && sg_net && sg_has_key() && !sg_bad_key && dl_round < 2 && (int)(sg_now() - sg_net_pause) >= 0) {
      if (dl_i >= app_n) {
        dl_i = 0;
        ++dl_round; /* un second tour pour les jeux ajoutes entre-temps */
      } else {
        Game gc = all_apps[dl_i++]; /* copie : la liste peut changer pendant ce temps */
        SgEnt tmp;
        memset(&tmp, 0, sizeof(tmp));
        unsigned x = sg_hash_of(&gc);
        snprintf(tmp.base, sizeof(tmp.base), SG_DIR "/%08x", x);
        int want[3] = {1, 1, 1};
        if (sg_dl_game(&tmp, &gc, want)) {
          ++sg_dl_done;
          done = 1;
        }
      }
    }
    if (!done) sceKernelDelayThread(30 * 1000);
  }
  return 0;
}

static void sg_start(void) {
  if (sg_thread >= 0) return;
  sg_buf = (unsigned char *)malloc(SG_BUF);
  if (!sg_buf) return;
  sceIoMkdir(SG_DIR, 0777);
  sg_def_type = vita2d_texture_get_alloc_memblock_type();
  sg_thread = sceKernelCreateThread("sgdb", sg_worker, 0x10000118, 0x10000, 0, 0, NULL);
  if (sg_thread >= 0) sceKernelStartThread(sg_thread, 0, NULL);
  /* lecture pour l'affichage : deux fils a part, plus prioritaires, jamais bloques par le reseau */
  SceUID a = sceKernelCreateThread("sgdb_jaq", sg_grid_thread, 0x10000108, 0x8000, 0, 0, NULL);
  if (a >= 0) sceKernelStartThread(a, 0, NULL);
  SceUID b = sceKernelCreateThread("sgdb_ban", sg_hero_thread, 0x10000108, 0x8000, 0, 0, NULL);
  if (b >= 0) sceKernelStartThread(b, 0, NULL);
}

/* Fil principal : demande des images d'un jeu (masque : 1 jaquette, 2 banniere, 4 logo) ; renvoie son entree. */
#define SGM_GRID 1
#define SGM_HERO 2
#define SGM_LOGO 4
static int sg_prio; /* distance a la selection de la prochaine demande */
static SgEnt *sg_want(Game *g, int mask) {
  if (!g) return NULL;
  sg_start();
  if (!sg_buf) return NULL;
  static unsigned net_try;
  if (!sg_net && sg_has_key() && g_frame - net_try > 300) { /* pas de Wi-Fi : nouvel essai toutes les 5 s environ */
    net_try = g_frame;
    sg_net = net_start();
  }
  SgEnt *free_e = NULL;
  for (int i = 0; i < SG_N; ++i) {
    SgEnt *e = &sg_ent[i];
    if (e->g == g) {
      e->seen = g_frame;
      if (mask & (SGM_HERO | SGM_LOGO)) e->hseen = g_frame;
      if (mask & SGM_GRID) e->prio = sg_prio;
      unsigned x = sg_x_of(e->base);
      for (int t = 0; t < 3; ++t) {
        if ((mask & (1 << t)) && e->st[t] == 3) e->st[t] = 0; /* image demandee maintenant */
        if (e->st[t] == 4 && sg_have(t, x)) e->st[t] = 0;    /* telechargee entre-temps */
      }
      return e;
    }
    if (!e->busy && g_frame - e->seen > 1 && (!free_e || !e->g || (free_e->g && e->seen < free_e->seen))) free_e = e;
  }
  if (!free_e) {
    sg_log("plus de place pour [%s]", g->name);
    return NULL;
  }
  for (int t = 0; t < 3; ++t) {
    if (free_e->tex[t]) tex_free_later(free_e->tex[t]);
    free_e->tex[t] = NULL;
    free_e->st[t] = 1; /* pas encore pret pour le fil */
  }
  sg_base_of(g, free_e->base, sizeof(free_e->base));
  free_e->has_tint = 0;
  free_e->fade[0] = free_e->fade[1] = free_e->fade[2] = 0;
  free_e->tint = 0;
  free_e->seen = g_frame;
  free_e->hseen = (mask & (SGM_HERO | SGM_LOGO)) ? g_frame : 0;
  free_e->g = g;
  free_e->prio = sg_prio;
  for (int t = 0; t < 3; ++t) free_e->st[t] = (mask & (1 << t)) ? 0 : 3;
  return free_e;
}

/* Images d'un jeu a refaire (choix dans la fenetre, autre jeu) ; toutes : cle changee. */
static void sg_forget(const Game *g) {
  for (int i = 0; i < SG_N; ++i) {
    SgEnt *e = &sg_ent[i];
    if (!e->g || e->busy || (g && e->g != g)) continue;
    for (int t = 0; t < 3; ++t) {
      if (g || !e->tex[t]) { /* cle changee : seulement les images qui manquaient */
        if (e->tex[t]) tex_free_later(e->tex[t]);
        e->tex[t] = NULL;
        e->fade[t] = 0;
        e->st[t] = 3; /* redemandee au prochain affichage */
        if (t == SGT_HERO) e->has_tint = 0;
      }
    }
  }
}

/* Nouvelle cle (clavier) : 32 caracteres 0-9 a-f, ou vide pour la retirer. */
static int sg_set_key(const char *k) {
  char v[40];
  int n = 0;
  for (const char *s = k; *s && n < 38; ++s)
    if (*s != ' ') v[n++] = (char)tolower((unsigned char)*s);
  v[n] = 0;
  if (n) {
    if (n != 32) return 0;
    for (int i = 0; i < n; ++i) if (hexv(v[i]) < 0) return 0;
  }
  custom_set("sgdb:key", n ? v : NULL);
  custom_save();
  sg_bad_key = 0;
  for (int i = 0; i < SG_N; ++i) { /* les jeux sans resultat sont recherches de nouveau */
    char p[80];
    if (!sg_ent[i].g) continue;
    snprintf(p, sizeof(p), "%s.none", sg_ent[i].base);
    sceIoRemove(p);
  }
  sg_forget(NULL);
  return 1;
}

/* Texte de la ligne Cle SteamGridDB. */
static void sg_key_text(char *out, int n) {
  const char *k = sg_key();
  if (!k[0]) snprintf(out, n, "%s", L("Aucune"));
  else if (sg_bad_key) snprintf(out, n, "%s", L("Refusée"));
  else snprintf(out, n, "****%s", k + strlen(k) - 4);
}

static void pk_clear(void) {
  ++pk_gen;
  for (int i = 0; i < PK_MAX; ++i) {
    if (pk_tex[i]) tex_free_later(pk_tex[i]);
    pk_tex[i] = NULL;
    pk_ts[i] = 0;
  }
  pk_first = 0;
}
static void pk_open_for(Game *g) {
  if (!net_start()) {
    snprintf(toast_text, sizeof(toast_text), "Réseau indisponible (Wi-Fi activé ?)");
    toast_time = 3.0f;
    return;
  }
  sg_start();
  if (!sg_buf) return;
  sg_net = 1;
  pk_game = g;
  sg_base_of(g, pk_base, sizeof(pk_base));
  pk_tab = 0;
  pk_clear();
  pk_n = pk_sel = 0;
  pk_state = 1;
  pk_req = 1;
  pk_open = 1;
}
static void pk_set_tab(int t) {
  if (pk_state == 1 || pk_state == 3) return;
  pk_tab = (t + 4) % 4;
  pk_clear();
  pk_n = pk_sel = 0;
  pk_state = 1;
  pk_req = 1;
}
static void pk_choose(void) {
  if (pk_state != 2 || pk_sel >= pk_n) return;
  pk_state = 3;
  pk_req = 2;
}
/* A chaque image : resultat d'un choix, apercu a charger. */
static void pk_poll(void) {
  static unsigned net_try;
  if (sg_thread >= 0 && !sg_net && sg_has_key() && g_frame - net_try > 600) { /* telechargement en arriere-plan : Wi-Fi */
    net_try = g_frame;
    sg_net = net_start();
  }
  if (!pk_open) {
    if (pk_tex[0] || pk_n) { /* fenetre fermee : apercus liberes */
      pk_clear();
      pk_n = 0;
    }
    return;
  }
  if (pk_done) {
    int ok = pk_done > 0;
    pk_done = 0;
    if (ok) sg_forget(pk_game);
    snprintf(toast_text, sizeof(toast_text), "%s",
             !ok ? "Échec du téléchargement" : pk_tab == 3 ? "Jeu changé : images mises à jour" : "Image appliquée");
    toast_time = 2.5f;
    if (ok && pk_tab == 3) pk_open = 0;
  }
  if (pk_state == 2 && pk_tab < 3 && pk_n > 0 && !pk_req) {
    for (int i = pk_first - 1; i <= pk_first + pk_vis; ++i)
      if (i >= 0 && i < pk_n && pk_ts[i] == 0) {
        pk_req = 3;
        break;
      }
  }
}

static void draw_sgdb_picker(void) {
  float w = 760, h = 452, x = (SCREEN_W - w) / 2, y = 46;
  modal_panel(x, y, w, h, 215);
  static const char *tabs[4] = {"Jaquette", "Bannière", "Logo", "Jeu"};
  float tx = x + 28;
  for (int t = 0; t < 4; ++t) {
    int on = t == pk_tab, tw = text_w(ST_SEMI, FS_BODY, tabs[t]);
    if (on) round_card(tx - 12, y + 16, tw + 24, 34, 17, T.sel_fill, T.acc, 1.0f);
    draw_text(ST_SEMI, (int)tx, (int)y + 40, FS_BODY, on ? T.text : T.muted, tabs[t]);
    tx += tw + 34;
  }
  char buf[96];
  fit_text(ST_REG, FS_SMALL, pk_game ? pk_game->name : "", (int)(x + w - 28 - tx - 10), buf, sizeof(buf));
  draw_text_right(ST_REG, (int)(x + w - 28), (int)y + 40, FS_SMALL, T.muted, buf);
  const char *msg = pk_state == 1 ? "Recherche..." : pk_state == 3 ? "Téléchargement..."
                    : pk_state == -1 ? "Échec (réseau ou serveur)."
                    : pk_state == -2 ? "Aucun jeu trouvé sur SteamGridDB : essaie l'onglet Jeu ou renomme le jeu."
                    : pk_state == -3 ? "Ajoute ta clé SteamGridDB (Réglages › Bibliothèque)."
                    : pk_n == 0 ? "Aucune image pour ce jeu." : NULL;
  float cy = y + 70;
  if (msg && pk_state != 3) draw_wrapped(ST_REG, (int)x + 28, (int)cy + 30, FS_BODY, (int)w - 56, 2, 24, T.text_soft, msg);
  if (pk_tab == 3 && pk_state >= 2) {
    int first = pk_sel > 7 ? pk_sel - 7 : 0;
    for (int k = 0; k < 8 && first + k < pk_n; ++k) {
      int i = first + k, sel = i == pk_sel, cur = pk_gid[i] == pk_cur_id;
      float ry = cy + k * 40;
      modal_row(x + 20, ry, w - 40, 34, sel);
      snprintf(buf, sizeof(buf), "%s%s", cur ? "> " : "", pk_name[i]);
      char cut[96];
      fit_text(sel ? ST_SEMI : ST_REG, FS_BODY, buf, (int)w - 80, cut, sizeof(cut));
      draw_text(sel ? ST_SEMI : ST_REG, (int)x + 40, (int)ry + 24, FS_BODY, cur ? T.acc_text : T.text, cut);
    }
  } else if (pk_state >= 2 && pk_n > 0) { /* apercus cote a cote, l'image choisie encadree */
    float iw = pk_tab == SGT_GRID ? 150 : pk_tab == SGT_HERO ? 330 : 250, ih = pk_tab == SGT_GRID ? 225 : pk_tab == SGT_HERO ? 107 : 110;
    float gap = 16;
    pk_vis = (int)((w - 40 + gap) / (iw + gap));
    if (pk_vis < 1) pk_vis = 1;
    pk_first = pk_sel - pk_vis / 2;
    if (pk_first > pk_n - pk_vis) pk_first = pk_n - pk_vis;
    if (pk_first < 0) pk_first = 0;
    float row_w = pk_vis * iw + (pk_vis - 1) * gap, ix0 = x + (w - row_w) / 2, iy = cy + (300 - ih) / 2;
    for (int k = 0; k < pk_vis && pk_first + k < pk_n; ++k) {
      int i = pk_first + k, on = i == pk_sel;
      float ix = ix0 + k * (iw + gap);
      if (on) glow(ix, iy, iw, ih, 8, 1.0f, 1.0f);
      round_rect(ix, iy, iw, ih, 8, pk_tab == SGT_LOGO ? C(58, 63, 74, 255) : with_alpha(T.card, 255));
      vita2d_texture *tx = pk_ts[i] == 2 ? pk_tex[i] : NULL;
      if (tx) {
        if (pk_tab == SGT_LOGO) {
          float tw = vita2d_texture_get_width(tx), th = vita2d_texture_get_height(tx), kk = fminf((iw - 16) / tw, (ih - 16) / th);
          vita2d_draw_texture_scale(tx, ix + (iw - tw * kk) / 2, iy + (ih - th * kk) / 2, kk, kk);
        } else tex_cover(tx, ix, iy, iw, ih, 8, C(255, 255, 255, 255));
      } else draw_text_center(ST_REG, (int)(ix + iw / 2), (int)(iy + ih / 2 + 6), FS_SMALL, T.muted, pk_ts[i] == 2 ? "-" : "...");
      if (on) round_outline_t(ix, iy, iw, ih, 8, 3.0f, T.acc);
    }
    if (pk_first > 0) draw_chev(x + 14, iy + ih / 2, 0, 1.0f);
    if (pk_first + pk_vis < pk_n) draw_chev(x + w - 14, iy + ih / 2, 1, 1.0f);
    snprintf(buf, sizeof(buf), "%d / %d", pk_sel + 1, pk_n);
    draw_text_center(ST_REG, (int)(x + w / 2), (int)(iy + ih + 30), FS_SMALL, T.text_soft, buf);
  }
  draw_hints((int)x + 28, (int)(y + h - 18), FS_SMALL, T.muted,
             pk_tab == 3 ? "X Appliquer;C Onglet;O Retour" : "X Appliquer;C Onglet;. Gauche / Droite : choisir;O Retour");
}

/* ======================================================================
 *  Vue Vitrine : grande banniere du jeu choisi, logo, infos, rangee de jaquettes verticales
 * ====================================================================== */
static unsigned int sc_tint; /* teinte affichee (glisse vers celle du jeu) */
static float sc_appear;
static Game *sc_last;
static int sc_still; /* images depuis le dernier changement de jeu */

static unsigned int mix_col(unsigned int a, unsigned int b, float t) {
  int r = (int)((a & 255) + (((int)(b & 255) - (int)(a & 255)) * t));
  int g = (int)(((a >> 8) & 255) + (((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * t));
  int bl = (int)(((a >> 16) & 255) + (((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t));
  return C(r, g, bl, 255);
}

/* Nom du jeu sur 3 lignes au plus, centre (case sans image). */
static void draw_text_wrap_center(const char *txt, float cx, float cy, float maxw, float pa) {
  char lines[3][64];
  int nl = 0;
  const char *p = txt;
  while (*p && nl < 3) {
    while (*p == ' ') ++p;
    int best = 0, i = 0;
    char tmp[64];
    while (p[i] && i < 63) {
      tmp[i] = p[i];
      tmp[i + 1] = 0;
      if ((p[i + 1] == ' ' || !p[i + 1]) && text_w(ST_SEMI, FS_SMALL, tmp) <= maxw) best = i + 1;
      ++i;
    }
    if (!best) best = i; /* mot trop long : coupe par fit_text */
    if (nl == 2 && p[best]) best = (int)strlen(p);
    char seg[128];
    snprintf(seg, sizeof(seg), "%.*s", best, p);
    fit_text(ST_SEMI, FS_SMALL, seg, (int)maxw, lines[nl], sizeof(lines[nl]));
    ++nl;
    p += best;
  }
  float y = cy - (nl - 1) * 10 + 6;
  for (int k = 0; k < nl; ++k) draw_text_center(ST_SEMI, (int)cx, (int)(y + k * 20), FS_SMALL, fade(T.text_soft, pa), lines[k]);
}

static void draw_view_showcase(Game **list, int n, int sel) {
  Game *g = list[sel];
  float pa = g_pa;
  int key = sg_has_key();
  sg_focus = g;
  sg_prio = 0;
  SgEnt *e = key ? sg_want(g, SGM_GRID | SGM_HERO | SGM_LOGO) : NULL;
  if (key && sc_still > 12) /* arrete sur ce jeu : banniere et logo des voisins prepares */
    for (int d = 1; d <= 1; ++d) {
      sg_prio = d;
      if (sel + d < n) sg_want(list[sel + d], SGM_HERO | SGM_LOGO);
      if (sel - d >= 0) sg_want(list[sel - d], SGM_HERO | SGM_LOGO);
    }
  if (g != sc_last) {
    sc_last = g;
    sc_appear = 0;
    sc_still = 0;
    for (int i = 0; i < SG_N; ++i) { /* bannieres et logos des jeux loin du choix : memoire rendue (ils reviennent du cache) */
      SgEnt *o = &sg_ent[i];
      if (!o->g || o->busy || g_frame - o->hseen < 60) continue;
      for (int t = SGT_HERO; t <= SGT_LOGO; ++t)
        if (o->st[t] == 2) {
          if (o->tex[t]) tex_free_later(o->tex[t]);
          o->tex[t] = NULL;
          o->fade[t] = 0;
          o->st[t] = 3;
        }
    }
  }
  ++sc_still;
  sc_appear += (1.0f - sc_appear) * 0.15f;
  /* teinte : couleur de la banniere, en fondu */
  unsigned int base = with_alpha(T.bg, 255);
  unsigned int want = opt_sg_tint && e && e->has_tint && e->tint ? mix_col(base, e->tint, 0.6f) : base;
  if (!sc_tint) sc_tint = want;
  sc_tint = mix_col(sc_tint, want, 0.08f);
  float hx = RAIL_W + g_ox, hy = BAR_H, hw = SCREEN_W - RAIL_W, hh = 270;
  if (opt_sg_tint) fill_rect(RAIL_W + g_ox, BAR_H, hw, 544 - BAR_H, fade(with_alpha(sc_tint, 140), pa));
  /* banniere (zoom lent), sinon le fond du jeu, sinon sa jaquette floutee */
  unsigned gx = sg_hash_of(g);
  /* image presente sur la carte mais pas encore lue : on attend (rien plutot que l'affichage par defaut) */
  int hero_wait = key && !(e && e->st[SGT_HERO] == 2) && sg_have(SGT_HERO, gx);
  int logo_wait = key && !(e && e->st[SGT_LOGO] == 2) && sg_have(SGT_LOGO, gx);
  vita2d_texture *hero = e && e->tex[SGT_HERO] ? e->tex[SGT_HERO] : NULL;
  if (e) for (int t = 0; t < 3; ++t) if (e->tex[t]) e->fade[t] += (1.0f - e->fade[t]) * 0.25f;
  /* avec une cle : seulement les images SteamGridDB, jamais melangees avec les autres */
  vita2d_texture *alt = key || hero ? NULL : g->bg ? g->bg : g->blur;
  if (!key && g->has_bg && !g->bg) bg_request(g);
  vita2d_texture *ht = hero ? hero : alt;
  fill_rect(hx, hy, hw, hh, fade(sc_tint, pa));
  if (ht) {
    float z = 1.0f;
    if (opt_sg_zoom && hero) {
      float ph = fmodf((float)(sceKernelGetProcessTimeWide() / 1000) / 14000.0f, 2.0f);
      z = 1.0f + 0.09f * (ph < 1 ? ph : 2 - ph);
    }
    float zw = hw * z, zh = hh * z;
    vita2d_enable_clipping();
    vita2d_set_clip_rectangle((int)hx, (int)hy, (int)(hx + hw), (int)(hy + hh));
    tex_cover(ht, hx - (zw - hw) * 0.7f, hy - (zh - hh) * 0.3f, zw, zh, 0,
              fade(C(255, 255, 255, 255), pa * (hero ? e->fade[SGT_HERO] : 0.75f * sc_appear)));
    vita2d_disable_clipping();
  }
  /* voiles : a gauche pour le texte, en bas pour fondre la banniere dans la rangee */
  grad2(hx, hy, 560, hh, fade(with_alpha(sc_tint, 180), pa), with_alpha(sc_tint, 0), 1);
  grad2(hx, hy + hh * 0.4f, hw, hh * 0.6f + 1, with_alpha(sc_tint, 0), fade(with_alpha(sc_tint, 240), pa), 0);
  fill_rect(hx, hy + hh, hw, FOOTER_Y - hy - hh, fade(with_alpha(sc_tint, 240), pa));
  /* logo, sinon le titre */
  vita2d_texture *logo = e ? e->tex[SGT_LOGO] : NULL;
  float lx = CONTENT_X + g_ox;
  if (logo) {
    float tw = vita2d_texture_get_width(logo), th = vita2d_texture_get_height(logo), k = fminf(430 / tw, 128 / th);
    vita2d_draw_texture_tint_scale(logo, lx, hy + 34 + 128 - th * k, k, k, fade(C(255, 255, 255, 255), pa * e->fade[SGT_LOGO]));
  } else if (!logo_wait) {
    char nm[96];
    fit_text(ST_SEMI, FS_HERO, g->name, CONTENT_R - CONTENT_X - 140, nm, sizeof(nm));
    draw_text(ST_SEMI, (int)lx, (int)(hy + 156), FS_HERO, fade(T.text, pa), nm);
  }
  draw_text(ST_REG, (int)lx, (int)(hy + 192), FS_SMALL, fade(T.acc_text, pa), opt_show_id ? g->detail : kind_label_ex(g, 0));
  {
    const Stat *st = stat_find(g->id, 0);
    char v[48];
    int x = (int)lx, y = (int)(hy + 218);
    const char *l1 = L("Temps de jeu");
    draw_text(ST_REG, x, y, FS_SMALL, fade(T.text_soft, pa), l1);
    x += text_w(ST_REG, FS_SMALL, l1) + 10;
    if (st && st->total) fmt_duration(st->total, v, sizeof(v));
    else snprintf(v, sizeof(v), "-");
    draw_text(ST_REG, x, y, FS_SMALL, fade(T.text, pa), v);
    x += text_w(ST_REG, FS_SMALL, v) + 28;
    const char *l2 = L("Dernière partie");
    draw_text(ST_REG, x, y, FS_SMALL, fade(T.text_soft, pa), l2);
    x += text_w(ST_REG, FS_SMALL, l2) + 10;
    if (g->last_played > 0) ago_text(g->last_played, v, sizeof(v));
    else snprintf(v, sizeof(v), "%s", L("Jamais lancé"));
    draw_text(ST_REG, x, y, FS_SMALL, fade(T.text, pa), v);
    char c[24];
    snprintf(c, sizeof(c), "%d / %d", sel + 1, n);
    if (key) draw_text_right(ST_REG, CONTENT_R + g_ox, y, FS_SMALL, fade(T.text_soft, pa), c);
    else draw_text_right(ST_REG, CONTENT_R + g_ox, y, FS_SMALL - 2, fade(T.muted, pa), "Images : ajoute ta clé SteamGridDB (Réglages › Bibliothèque)");
  }
  /* rangee de jaquettes verticales */
  float cw = 104, ch = 156, pitch = 118, bottom = FOOTER_Y - 10;
  int k = (int)((CONTENT_R - CONTENT_X + 24) / pitch);
  int first = sel - 2;
  if (first > n - k) first = n - k;
  if (first < 0) first = 0;
  for (int pass = 0; pass < 2; ++pass)
    for (int kk = 0; kk < k; ++kk) {
      int i = first + kk;
      if (i >= n) break;
      int on = i == sel && g_zone == ZONE_CONTENT;
      if ((pass == 1) != on) continue; /* la jaquette choisie par-dessus */
      Game *gg = list[i];
      gg->seen = g_frame;
      float s = on ? 1.12f : 1.0f, w = cw * s, h = ch * s;
      float x = CONTENT_X + kk * pitch + g_ox - (w - cw) / 2, y = bottom - h;
      sg_prio = i > sel ? i - sel : sel - i;
      SgEnt *ge = key ? sg_want(gg, SGM_GRID) : NULL;
      if (on) glow(x, y, w, h, 8, 1.0f, pa);
      int grid_wait = key && !(ge && ge->st[SGT_GRID] == 2) && sg_have(SGT_GRID, sg_hash_of(gg));
      if (ge && ge->tex[SGT_GRID]) {
        ge->fade[SGT_GRID] += (1.0f - ge->fade[SGT_GRID]) * 0.25f;
        round_rect(x, y, w, h, 8, fade(with_alpha(T.card, 230), pa));
        tex_cover(ge->tex[SGT_GRID], x, y, w, h, 8, fade(C(255, 255, 255, 255), pa * ge->fade[SGT_GRID]));
      } else if (grid_wait) { /* la jaquette arrive : cadre vide, pas la jaquette par defaut */
        round_rect(x, y, w, h, 8, fade(with_alpha(T.card, 230), pa));
      } else if (key) { /* pas d'image SteamGridDB : le nom du jeu */
        round_rect(x, y, w, h, 8, fade(with_alpha(T.card, 230), pa));
        draw_text_wrap_center(gg->name, x + w / 2, y + h / 2, w - 14, pa);
      } else {
        round_rect(x, y, w, h, 8, fade(with_alpha(T.card, 230), pa));
        draw_thumb(gg, x + w / 2, y + 6, w - 12, h - 12, pa);
      }
      if (on) round_outline_t(x, y, w, h, 8, 3.0f, fade(T.acc, pa));
      hit_add(x - g_ox, y, w, h, H_ITEM, i);
    }
  if (key) /* jaquettes juste avant et apres l'ecran : deja la en defilant */
    for (int d = 1; d <= 4; ++d) {
      int b = first - d, a = first + k - 1 + d;
      if (b >= 0) {
        sg_prio = sel - b;
        sg_want(list[b], SGM_GRID);
      }
      if (a < n) {
        sg_prio = a - sel;
        sg_want(list[a], SGM_GRID);
      }
    }
  if (first > 0) draw_chev(CONTENT_X - 12 + g_ox, bottom - ch / 2, 0, pa);
  if (first + k < n) draw_chev(CONTENT_R + 8 + g_ox, bottom - ch / 2, 1, pa);
}
