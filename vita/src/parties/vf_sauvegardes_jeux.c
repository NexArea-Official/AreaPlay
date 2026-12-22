/* Area Play - Sauvegardes des jeux (PSP et RetroArch). Partie de main.c (incluse par lui, ne pas compiler seule). */
/* ======================================================================
 *  Fenetre Sauvegardes (SELECT > Sauvegardes...) : creer une copie, la restituer, la supprimer ; synchroniser (a venir).
 *  Jeux PSP : dossiers ux0:pspemu/PSP/SAVEDATA/<ID>... (ex. ULES00151DATA00).
 *  Jeux RetroArch : <nom de la ROM>.srm dans le dossier des sauvegardes de RetroArch (retroarch.cfg, ou savefiles),
 *  un sous-dossier par coeur, ou a cote de la ROM.
 *  Rangement (memes noms de systemes qu'Emulation Hub / Save Sync : Sony/PSP, Nintendo/SNES...) :
 *    sauvegardes/Historique/<Constructeur>/<Systeme>/<jeu>/<AAAAMMJJ_HHMMSS>/ : copies datees (+ info.txt), pour revenir en arriere ;
 *    sauvegardes/Partage/<Constructeur>/<Systeme>/... : la derniere sauvegarde de chaque jeu, telle quelle (dossiers
 *    SAVEDATA, .srm...), a copier sur PC, a garder avant un formatage ou a synchroniser.
 *  Les 3 plus recentes sont gardees. Avant une restitution, la sauvegarde actuelle est copiee.
 * ====================================================================== */
#define SV_ROOT DATA_DIR "/sauvegardes"
#define SV_PSP_DIR "ux0:pspemu/PSP/SAVEDATA" /* jeux PSP et PS1 (Adrenaline : carte memoire SCEVMC0.VMP) */
#define SV_VITA_DIR "ux0:user/00/savedata" /* jeux PS Vita : chiffrees pour la console, copies valables sur elle seule */
#define SV_KEEP 3
#define SV_MAX_SRC 12
#define SV_MAX_COPIES 16

typedef struct {
  char path[160]; /* chemin actuel (fichier ou dossier) */
  char rel[64];   /* nom dans la copie */
} SvSrc;
typedef struct {
  char name[20]; /* AAAAMMJJ_HHMMSS */
  unsigned crc;
  int size;
} SvCopy;

static void svl_refresh_sel(void);
static int sv_open, sv_sel, sv_confirm; /* sv_open : 1 = actions du jeu choisi (sinon la liste) ; sv_confirm : 1 restituer, 2 supprimer */
static Game *sv_game;
static SvSrc sv_src[SV_MAX_SRC];
static int sv_nsrc;
enum { SV_NONE, SV_RA, SV_PSP, SV_PS1, SV_VITA };
static int sv_type; /* type de la sauvegarde du jeu (sv_find) */
static const char *sv_type_name(int t) { return t == SV_RA ? "RetroArch" : t == SV_PS1 ? "PS1" : t == SV_VITA ? "PS Vita" : "PSP"; }
static SvCopy sv_copies[SV_MAX_COPIES];
static int sv_ncopies;
static char sv_key[192]; /* dossier des copies du jeu (Historique/<systeme>/<jeu>) */
static char sv_sys[40];  /* systeme du jeu : "Sony/PSP", "Nintendo/SNES"... */
static unsigned sv_cur_crc;
static int sv_cur_size; /* -1 = pas de sauvegarde actuelle */

/* Dossier des sauvegardes de RetroArch (retroarch.cfg : savefile_directory). */
static void sv_ra_dir_read(char *out, int n);
static void sv_ra_dir(char *out, int n) { /* lu une fois (retroarch.cfg) */
  static char dir[120];
  if (!dir[0]) sv_ra_dir_read(dir, sizeof(dir));
  snprintf(out, n, "%s", dir);
}
static void sv_ra_dir_read(char *out, int n) {
  snprintf(out, n, "ux0:data/retroarch/savefiles");
  static char cfg[16384];
  int len = read_file("ux0:data/retroarch/retroarch.cfg", (unsigned char *)cfg, (int)sizeof(cfg) - 1);
  if (len <= 0) return;
  cfg[len] = 0;
  char *p = strstr(cfg, "\nsavefile_directory");
  if (!p) return;
  p = strchr(p, '"');
  if (!p) return;
  char *e = strchr(++p, '"');
  if (!e || e == p || e - p >= n || !strncmp(p, "default", 7)) return;
  snprintf(out, n, "%.*s", (int)(e - p), p);
  int l = (int)strlen(out);
  while (l > 0 && (out[l - 1] == '/' || out[l - 1] == '\\')) out[--l] = 0;
}

/* Nom de la ROM sans dossier ni extension. */
static void sv_rom_base(const Game *g, char *out, int n) {
  const char *s = strrchr(g->src_path, '/');
  s = s ? s + 1 : g->src_path;
  snprintf(out, n, "%s", s);
  char *dot = strrchr(out, '.');
  if (dot) *dot = 0;
}

/* Identifiant d'un disque PS1 (SLES00972, SCUS94163, PCPX...) : pas un jeu Vita (PCSB...) ni PSP. */
static int sv_is_ps1_id(const char *id) {
  if (strlen(id) != 9 || is_psp_id(id)) return 0;
  if (id[0] != 'S' && strncmp(id, "PAPX", 4) && strncmp(id, "PCPX", 4) && strncmp(id, "PCPD", 4)) return 0; /* SLES, SCUS... */
  for (int i = 0; i < 4; ++i)
    if (!isupper((unsigned char)id[i])) return 0;
  for (int i = 4; i < 9; ++i)
    if (!isdigit((unsigned char)id[i])) return 0;
  return 1;
}
#define SV_ADR_ID(id) (is_psp_id(id) || sv_is_ps1_id(id)) /* sauvegarde dans SAVEDATA d'Adrenaline */

/* Identifiant PSP ou PS1 du jeu (ULES00151, SLES00972...) : le sien, ou, pour une bulle d'Adrenaline Bubbles
 * Manager (PSPEMUxxx), celui du jeu indique dans data/boot.bin (ISO, CSO ou EBOOT). 0 si inconnu. */
static int sv_psp_id_read(const Game *g, char *out, int n);
static int sv_psp_id(const Game *g, char *out, int n) {
  static char ids[MAX_TOTAL][12];
  static signed char known[MAX_TOTAL]; /* 0 inconnu, 1 trouve, -1 aucun */
  int k = g >= all_apps && g < all_apps + MAX_TOTAL ? (int)(g - all_apps) : -1;
  if (k < 0) return sv_psp_id_read(g, out, n);
  if (!known[k]) known[k] = sv_psp_id_read(g, ids[k], sizeof(ids[0])) ? 1 : -1;
  if (known[k] < 0) return 0;
  snprintf(out, n, "%s", ids[k]);
  return 1;
}
static int sv_psp_id_read(const Game *g, char *out, int n) {
  if (SV_ADR_ID(g->id)) {
    snprintf(out, n, "%s", g->id);
    return 1;
  }
  if (strncmp(g->id, "PSPEMU", 6) != 0) return 0;
  unsigned char b[0x140];
  char p[64], gp[160];
  snprintf(p, sizeof(p), "ux0:app/%s/data/boot.bin", g->id);
  int len = read_file(p, b, sizeof(b));
  if (len < 0x60) return 0;
  int off = memcmp(b, "ABB", 3) == 0 && len >= 0x140 ? 0x40 : 0x20; /* format recent / ancien (comme app_is_ps1) */
  snprintf(gp, sizeof(gp), "%.*s", (int)sizeof(gp) - 1, (const char *)b + off);
  CacheRec r;
  memset(&r, 0, sizeof(r));
  if (!(ends_with_ci(gp, ".pbp") ? parse_pbp(gp, &r) : parse_iso(gp, &r)) || !SV_ADR_ID(r.id)) return 0;
  snprintf(out, n, "%s", r.id);
  return 1;
}

/* Dossiers de SAVEDATA, lus une fois a l'ouverture de l'ecran Sauvegardes (sinon : a chaque jeu, tres lent). */
static int svl_open;
static char (*sv_sd)[48];
static int sv_sdn = -1;
static void sv_sd_load(void) {
  if (!sv_sd) sv_sd = malloc(1024 * 48);
  sv_sdn = 0;
  SceUID d = sv_sd ? sceIoDopen(SV_PSP_DIR) : -1;
  if (d < 0) return;
  SceIoDirent e;
  for (;;) {
    memset(&e, 0, sizeof(e));
    if (sceIoDread(d, &e) <= 0 || sv_sdn >= 1024) break;
    if (SCE_S_ISDIR(e.d_stat.st_mode) && e.d_name[0] != '.') snprintf(sv_sd[sv_sdn++], 48, "%s", e.d_name);
  }
  sceIoDclose(d);
}


/* Systeme d'une ROM, nomme comme dans Emulation Hub (Constructeur/Systeme). */
static const char *sv_ra_sys(const Game *g) {
  static const struct {
    int db;
    const char *name;
  } map[] = {{DB_PS1, "Sony/PlayStation"}, {DB_PSP, "Sony/PSP"}, {DB_SNES, "Nintendo/SNES"}, {DB_NES, "Nintendo/NES"},
             {DB_GB, "Nintendo/GameBoy"}, {DB_GBC, "Nintendo/GameBoyColor"}, {DB_GBA, "Nintendo/GameBoyAdvance"},
             {DB_N64, "Nintendo/N64"}, {DB_NDS, "Nintendo/NintendoDS"}, {DB_3DS, "Nintendo/Nintendo3DS"},
             {DB_VB, "Nintendo/VirtualBoy"}, {DB_MD, "Sega/MegaDrive"}, {DB_SMS, "Sega/MasterSystem"},
             {DB_GG, "Sega/GameGear"}, {DB_MCD, "Sega/MegaCD"}, {DB_32X, "Sega/32X"}, {DB_DC, "Sega/Dreamcast"},
             {DB_PCE, "NEC/PCEngine"}, {DB_PCECD, "NEC/PCEngineCD"}, {DB_NGP, "SNK/NeoGeoPocket"},
             {DB_NEOCD, "SNK/NeoGeoCD"}, {DB_WS, "Bandai/WonderSwan"}, {DB_A2600, "Atari/Atari2600"},
             {DB_A5200, "Atari/Atari5200"}, {DB_A7800, "Atari/Atari7800"}, {DB_LYNX, "Atari/Lynx"},
             {DB_FBNEO, "Arcade/Arcade"}, {DB_MAME, "Arcade/MAME"}, {DB_ZX, "Sinclair/ZXSpectrum"},
             {DB_MSX, "Microsoft/MSX"}, {DB_C64, "Commodore/C64"}, {DB_VECTREX, "GCE/Vectrex"}};
  int db = rom_db_of(g);
  for (int i = 0; i < (int)(sizeof(map) / sizeof(map[0])); ++i)
    if (map[i].db == db) return map[i].name;
  return "Autres/Retro";
}
/* Nom de fichier sur la carte : sans \ / : * ? " < > | */
static void sv_safe_name(const char *in, char *out, int n) {
  int o = 0;
  for (; *in && o < n - 1; ++in) out[o++] = strchr("\\/:*?\"<>|", *in) ? '_' : *in;
  out[o] = 0;
}
/* Cree tous les dossiers d'un chemin. */
static void sv_mkdirs(const char *path) {
  char d[256];
  snprintf(d, sizeof(d), "%s", path);
  for (char *c = strchr(d, '/'); c; c = strchr(c + 1, '/')) {
    *c = 0;
    sceIoMkdir(d, 0777);
    *c = '/';
  }
  sceIoMkdir(d, 0777);
}
/* Dossier de sauvegarde Vita avec de vrais fichiers (pas seulement sce_sys / sce_pfs, que beaucoup de portages
 * creent sans rien y mettre : leurs sauvegardes sont ailleurs, les afficher tromperait). */
static int sv_dir_has_data(const char *dir) {
  SceUID d = sceIoDopen(dir);
  if (d < 0) return 0;
  int any = 0;
  SceIoDirent e;
  while (!any) {
    memset(&e, 0, sizeof(e));
    if (sceIoDread(d, &e) <= 0) break;
    any = e.d_name[0] != '.' && strcmp(e.d_name, "sce_sys") && strcmp(e.d_name, "sce_pfs");
  }
  sceIoDclose(d);
  return any;
}

/* Trouve les fichiers et dossiers de sauvegarde du jeu (sv_src) et le nom de son dossier de copies (sv_key). */
static void sv_find(const Game *g) {
  sv_nsrc = 0;
  sv_key[0] = 0;
  sv_sys[0] = 0;
  sv_type = SV_NONE;
  if (!g) return;
  if (g->rom && g->src_path[0]) { /* RetroArch */
    sv_type = SV_RA;
    char base[100], dir[120], p[200];
    sv_rom_base(g, base, sizeof(base));
    char safe[100];
    sv_safe_name(base, safe, sizeof(safe));
    snprintf(sv_sys, sizeof(sv_sys), "%s", sv_ra_sys(g));
    snprintf(sv_key, sizeof(sv_key), SV_ROOT "/Historique/%s/%s", sv_sys, safe);
    sv_ra_dir(dir, sizeof(dir));
    snprintf(p, sizeof(p), "%s/%s.srm", dir, base);
    if (!file_exists(p)) { /* un sous-dossier par coeur */
      p[0] = 0;
      SceUID d = sceIoDopen(dir);
      if (d >= 0) {
        SceIoDirent e;
        for (;;) {
          memset(&e, 0, sizeof(e));
          if (sceIoDread(d, &e) <= 0) break;
          if (!SCE_S_ISDIR(e.d_stat.st_mode) || e.d_name[0] == '.') continue;
          char q[200];
          snprintf(q, sizeof(q), "%s/%s/%s.srm", dir, e.d_name, base);
          if (file_exists(q)) {
            snprintf(p, sizeof(p), "%s", q);
            break;
          }
        }
        sceIoDclose(d);
      }
    }
    if (!p[0]) { /* a cote de la ROM */
      snprintf(p, sizeof(p), "%s", g->src_path);
      char *dot = strrchr(p, '.');
      if (dot && (size_t)(dot - p) + 5 < sizeof(p)) strcpy(dot, ".srm");
      if (!file_exists(p)) snprintf(p, sizeof(p), "%s/%s.srm", dir, base); /* place par defaut (restitution) */
    }
    snprintf(sv_src[0].path, sizeof(sv_src[0].path), "%s", p);
    snprintf(sv_src[0].rel, sizeof(sv_src[0].rel), "%.59s.srm", base);
    sv_nsrc = 1;
    return;
  }
  char id[16];
  if (!sv_psp_id(g, id, sizeof(id))) { /* pas PSP / PS1 : jeu PS Vita ou portage qui a un dossier de sauvegarde */
    if (g->kind == KIND_HB) return; /* classement de l'utilisateur : un homebrew n'a rien a sauvegarder */
    char vp[64];
    snprintf(vp, sizeof(vp), SV_VITA_DIR "/%s", g->id);
    SceIoStat vs;
    if (!g->id[0] || sceIoGetstat(vp, &vs) < 0 || !SCE_S_ISDIR(vs.st_mode) || !sv_dir_has_data(vp)) return;
    sv_type = SV_VITA;
    snprintf(sv_sys, sizeof(sv_sys), "Sony/PSVita");
    snprintf(sv_key, sizeof(sv_key), SV_ROOT "/Historique/%s/%s", sv_sys, g->id);
    snprintf(sv_src[0].path, sizeof(sv_src[0].path), "%s", vp);
    snprintf(sv_src[0].rel, sizeof(sv_src[0].rel), "%s", g->id);
    sv_nsrc = 1;
    return;
  }
  sv_type = sv_is_ps1_id(id) ? SV_PS1 : SV_PSP;
  snprintf(sv_sys, sizeof(sv_sys), "%s", sv_type == SV_PS1 ? "Sony/PlayStation" : "Sony/PSP");
  snprintf(sv_key, sizeof(sv_key), SV_ROOT "/Historique/%s/%s", sv_sys, id);
  if (!(svl_open && sv_sdn >= 0)) sv_sd_load(); /* hors de l'ecran Sauvegardes : liste a jour */
  for (int i = 0; i < sv_sdn && sv_nsrc < SV_MAX_SRC; ++i) {
    if (strncasecmp(sv_sd[i], id, 9) != 0) continue;
    snprintf(sv_src[sv_nsrc].path, sizeof(sv_src[0].path), SV_PSP_DIR "/%s", sv_sd[i]);
    snprintf(sv_src[sv_nsrc].rel, sizeof(sv_src[0].rel), "%s", sv_sd[i]);
    ++sv_nsrc;
  }
}

/* Empreinte d'un fichier ou d'un dossier : crc32 des noms, tailles et dates de modification (sans lire le contenu :
 * rapide, meme pour les sauvegardes Vita de centaines de fichiers). Les copies gardent les dates d'origine. */
typedef struct {
  char name[64];
  SceIoStat st;
} SvEnt;
static int sv_ent_cmp(const void *a, const void *b) { return strcmp(((const SvEnt *)a)->name, ((const SvEnt *)b)->name); }
static void sv_hash_mix(unsigned *crc, int *size, const char *rel, const SceIoStat *st) {
  *crc = (unsigned)crc32(*crc, (const Bytef *)rel, (uInt)strlen(rel));
  if (SCE_S_ISDIR(st->st_mode)) return;
  unsigned long long sz = (unsigned long long)st->st_size;
  *crc = (unsigned)crc32(*crc, (const Bytef *)&sz, sizeof(sz));
  *crc = (unsigned)crc32(*crc, (const Bytef *)&st->st_mtime, sizeof(st->st_mtime));
  *size += (int)st->st_size;
}
static void sv_hash_dir(const char *path, const char *rel, unsigned *crc, int *size) {
  enum { SV_NAMES = 512 };
  SvEnt *ents = malloc(SV_NAMES * sizeof(SvEnt));
  int nn = 0;
  SceUID d = ents ? sceIoDopen(path) : -1;
  if (d < 0) {
    free(ents);
    return;
  }
  SceIoDirent e;
  for (;;) {
    memset(&e, 0, sizeof(e));
    if (sceIoDread(d, &e) <= 0) break;
    if (e.d_name[0] == '.' || nn >= SV_NAMES) continue;
    snprintf(ents[nn].name, sizeof(ents[0].name), "%s", e.d_name);
    ents[nn++].st = e.d_stat;
  }
  sceIoDclose(d);
  qsort(ents, nn, sizeof(SvEnt), sv_ent_cmp); /* meme empreinte quel que soit l'ordre de lecture */
  for (int i = 0; i < nn; ++i) {
    char p[256], r[128];
    snprintf(p, sizeof(p), "%s/%s", path, ents[i].name);
    snprintf(r, sizeof(r), "%s/%s", rel, ents[i].name);
    sv_hash_mix(crc, size, r, &ents[i].st);
    if (SCE_S_ISDIR(ents[i].st.st_mode)) sv_hash_dir(p, r, crc, size);
  }
  free(ents);
}
static void sv_hash_tree(const char *path, const char *rel, unsigned *crc, int *size) {
  SceIoStat st;
  if (sceIoGetstat(path, &st) < 0) return;
  sv_hash_mix(crc, size, rel, &st);
  if (SCE_S_ISDIR(st.st_mode)) sv_hash_dir(path, rel, crc, size);
}

static void sv_current(void) {
  sv_cur_crc = 0;
  sv_cur_size = -1;
  int any = 0, size = 0;
  for (int i = 0; i < sv_nsrc; ++i) {
    SceIoStat st;
    if (sceIoGetstat(sv_src[i].path, &st) < 0) continue;
    any = 1;
    sv_hash_tree(sv_src[i].path, sv_src[i].rel, &sv_cur_crc, &size);
  }
  if (any) sv_cur_size = size;
}

static int sv_cmp_copy(const void *a, const void *b) { /* plus recente d'abord */
  return strcmp(((const SvCopy *)b)->name, ((const SvCopy *)a)->name);
}

static void sv_list_copies(void) {
  sv_ncopies = 0;
  SceUID d = sceIoDopen(sv_key);
  if (d < 0) return;
  SceIoDirent e;
  for (;;) {
    memset(&e, 0, sizeof(e));
    if (sceIoDread(d, &e) <= 0) break;
    if (!SCE_S_ISDIR(e.d_stat.st_mode) || e.d_name[0] == '.' || sv_ncopies >= SV_MAX_COPIES) continue;
    SvCopy *c = &sv_copies[sv_ncopies];
    snprintf(c->name, sizeof(c->name), "%.19s", e.d_name);
    c->crc = 0;
    c->size = 0;
    char p[288], info[96];
    snprintf(p, sizeof(p), "%s/%s/info.txt", sv_key, e.d_name);
    int n = read_file(p, (unsigned char *)info, (int)sizeof(info) - 1);
    if (n <= 0) continue; /* copie inachevee : ignoree */
    info[n] = 0;
    sscanf(info, "crc=%x size=%d", &c->crc, &c->size);
    ++sv_ncopies;
  }
  sceIoDclose(d);
  qsort(sv_copies, sv_ncopies, sizeof(SvCopy), sv_cmp_copy);
}

/* Copie un fichier ou un dossier (recursif). */
static int sv_copy_tree(const char *src, const char *dst) {
  SceIoStat st;
  if (sceIoGetstat(src, &st) < 0) return 0;
  if (!SCE_S_ISDIR(st.st_mode)) {
    int ok = tool_copy(src, dst);
    if (ok) sceIoChstat(dst, &st, SCE_CST_MT); /* meme date : l'empreinte de la copie = celle de l'original */
    return ok;
  }
  sceIoMkdir(dst, 0777);
  SceUID d = sceIoDopen(src);
  if (d < 0) return 0;
  int ok = 1;
  SceIoDirent e;
  for (;;) {
    memset(&e, 0, sizeof(e));
    if (sceIoDread(d, &e) <= 0) break;
    if (e.d_name[0] == '.') continue;
    char s[256], t[256];
    snprintf(s, sizeof(s), "%s/%s", src, e.d_name);
    snprintf(t, sizeof(t), "%s/%s", dst, e.d_name);
    ok &= sv_copy_tree(s, t);
  }
  sceIoDclose(d);
  return ok;
}

/* Partage : la sauvegarde actuelle, telle quelle, a la place de la precedente (apres une copie ou une restitution). */
static void sv_share_update(void) {
  char share[160];
  snprintf(share, sizeof(share), SV_ROOT "/Partage/%s", sv_sys);
  sv_mkdirs(share);
  for (int i = 0; i < sv_nsrc; ++i) {
    SceIoStat st;
    if (sceIoGetstat(sv_src[i].path, &st) < 0) continue;
    char d3[320];
    snprintf(d3, sizeof(d3), "%s/%s", share, sv_src[i].rel);
    if (SCE_S_ISDIR(st.st_mode)) tool_rmtree(d3);
    else sceIoRemove(d3);
    sv_copy_tree(sv_src[i].path, d3);
  }
}

static int sv_no_share; /* 1 : la copie ne remplace pas le Partage (on va y prendre la sauvegarde) */
/* Cree une copie de la sauvegarde actuelle. 1 si ok. */
static int sv_backup(void) {
  sv_current();
  if (sv_cur_size < 0) return 0;
  SceDateTime t;
  sceRtcGetCurrentClockLocalTime(&t);
  char name[20], dir[256];
  snprintf(name, sizeof(name), "%04d%02d%02d_%02d%02d%02d", t.year, t.month, t.day, t.hour, t.minute, t.second);
  snprintf(dir, sizeof(dir), "%s/%s", sv_key, name);
  sv_mkdirs(dir);
  int ok = 1;
  for (int i = 0; i < sv_nsrc; ++i) {
    SceIoStat st;
    if (sceIoGetstat(sv_src[i].path, &st) < 0) continue;
    char d2[320];
    snprintf(d2, sizeof(d2), "%s/%s", dir, sv_src[i].rel);
    ok &= sv_copy_tree(sv_src[i].path, d2);
  }
  if (!ok) { /* copie incomplete : retiree */
    tool_rmtree(dir);
    return 0;
  }
  if (!sv_no_share) sv_share_update();
  char info[64], ip[288];
  snprintf(info, sizeof(info), "crc=%08x size=%d\n", sv_cur_crc, sv_cur_size);
  snprintf(ip, sizeof(ip), "%s/info.txt", dir);
  SceUID f = sceIoOpen(ip, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (f >= 0) {
    sceIoWrite(f, info, strlen(info));
    sceIoClose(f);
  }
  sv_list_copies();
  for (int i = sv_ncopies - 1; i >= SV_KEEP; --i) { /* les plus anciennes au-dela de 5 */
    char old[256];
    snprintf(old, sizeof(old), "%s/%s", sv_key, sv_copies[i].name);
    tool_rmtree(old);
  }
  sv_list_copies();
  return 1;
}

/* Remet une copie a la place de la sauvegarde actuelle (copiee d'abord si elle differe de toutes les copies). */
static int sv_restore(int idx) {
  if (idx < 0 || idx >= sv_ncopies) return 0;
  char name[20];
  snprintf(name, sizeof(name), "%s", sv_copies[idx].name);
  sv_current();
  int known = 0;
  for (int i = 0; i < sv_ncopies; ++i)
    if (sv_copies[i].crc == sv_cur_crc && sv_copies[i].size == sv_cur_size) known = 1;
  if (sv_cur_size >= 0 && !known && !sv_backup()) return 0;
  char dir[256];
  snprintf(dir, sizeof(dir), "%s/%s", sv_key, name);
  int ok = 1;
  if (sv_game && sv_game->rom) { /* RetroArch : un fichier */
    char s[320];
    snprintf(s, sizeof(s), "%s/%s", dir, sv_src[0].rel);
    ok = tool_copy(s, sv_src[0].path);
  } else { /* PSP / PS1 / PS Vita : chaque dossier de la copie remplace celui du jeu */
    SceUID d = sceIoDopen(dir);
    if (d < 0) return 0;
    SceIoDirent e;
    for (;;) {
      memset(&e, 0, sizeof(e));
      if (sceIoDread(d, &e) <= 0) break;
      if (!SCE_S_ISDIR(e.d_stat.st_mode) || e.d_name[0] == '.') continue;
      char s[320], t[220];
      snprintf(s, sizeof(s), "%s/%s", dir, e.d_name);
      snprintf(t, sizeof(t), "%s/%s", sv_type == SV_VITA ? SV_VITA_DIR : SV_PSP_DIR, e.d_name);
      tool_rmtree(t);
      ok &= sv_copy_tree(s, t);
    }
    sceIoDclose(d);
  }
  sv_find(sv_game);
  sv_current();
  if (ok) sv_share_update();
  return ok;
}

/* Date de modification la plus recente d'un fichier ou d'un dossier (tick RTC, 0 si absent). */
static void sv_newest(const char *path, unsigned long long *best) {
  SceIoStat st;
  if (sceIoGetstat(path, &st) < 0) return;
  if (!SCE_S_ISDIR(st.st_mode)) {
    SceRtcTick t;
    if (sceRtcGetTick(&st.st_mtime, &t) >= 0 && t.tick > *best) *best = t.tick;
    return;
  }
  SceUID d = sceIoDopen(path);
  if (d < 0) return;
  SceIoDirent e;
  for (;;) {
    memset(&e, 0, sizeof(e));
    if (sceIoDread(d, &e) <= 0) break;
    if (e.d_name[0] == '.') continue;
    char p[320];
    snprintf(p, sizeof(p), "%s/%s", path, e.d_name);
    sv_newest(p, best);
  }
  sceIoDclose(d);
}

/* Apres sv_find : 1 si le Partage contient une sauvegarde differente et plus recente que celle du jeu
 * (venue d'un autre appareil ou copiee a la main). */
static int sv_share_newer(void) {
  if (!sv_key[0] || sv_nsrc == 0) return 0;
  unsigned crc = 0;
  int size = 0, any = 0;
  unsigned long long ts = 0, tc = 0;
  for (int i = 0; i < sv_nsrc; ++i) {
    char p[320];
    SceIoStat st;
    snprintf(p, sizeof(p), SV_ROOT "/Partage/%s/%s", sv_sys, sv_src[i].rel);
    if (sceIoGetstat(p, &st) < 0) continue;
    any = 1;
    sv_hash_tree(p, sv_src[i].rel, &crc, &size);
    sv_newest(p, &ts);
    sv_newest(sv_src[i].path, &tc);
  }
  if (!any) return 0;
  sv_current();
  if (sv_cur_size >= 0 && crc == sv_cur_crc && size == sv_cur_size) return 0;
  return ts > tc;
}

static int sv_saved_state(void);
/* Remet la sauvegarde du Partage a la place de celle du jeu (celle du jeu est d'abord copiee dans l'Historique). */
static int sv_share_restore(void) {
  if (sv_saved_state() == 0) { /* sauvegarde actuelle pas encore copiee : on la garde */
    sv_no_share = 1;
    int b = sv_backup();
    sv_no_share = 0;
    if (!b) return 0;
  }
  int ok = 1;
  for (int i = 0; i < sv_nsrc; ++i) {
    char p[320];
    SceIoStat st;
    snprintf(p, sizeof(p), SV_ROOT "/Partage/%s/%s", sv_sys, sv_src[i].rel);
    if (sceIoGetstat(p, &st) < 0) continue;
    if (SCE_S_ISDIR(st.st_mode)) tool_rmtree(sv_src[i].path);
    else sceIoRemove(sv_src[i].path);
    ok &= sv_copy_tree(p, sv_src[i].path);
  }
  sv_current();
  return ok;
}

/* Le jeu a-t-il une sauvegarde (ou des copies) ? Pour la ligne Sauvegardes du menu SELECT. */
static int sv_game_has(Game *g) {
  if (!g) return 0;
  sv_find(g);
  if (!sv_key[0]) return 0;
  for (int i = 0; i < sv_nsrc; ++i) {
    SceIoStat st;
    if (sceIoGetstat(sv_src[i].path, &st) >= 0) return 1;
  }
  SceUID d = sceIoDopen(sv_key);
  if (d >= 0) {
    sceIoDclose(d);
    return 1;
  }
  return 0;
}

/* Lignes : 0 creer, 1 synchroniser, puis les copies. */
#define SV_ROWS (2 + sv_ncopies)

static void sv_toast(const char *t) {
  snprintf(toast_text, sizeof(toast_text), "%s", L(t));
  toast_time = 2.5f;
}

static void sv_input(unsigned pressed) {
  if (sv_confirm) {
    if (pressed & SCE_CTRL_CROSS) {
      int c = sv_sel - 2;
      if (sv_confirm == 1) sv_toast(sv_restore(c) ? "Sauvegarde restituée" : "Restitution impossible");
      else if (c >= 0 && c < sv_ncopies) {
        char old[256];
        snprintf(old, sizeof(old), "%s/%s", sv_key, sv_copies[c].name);
        tool_rmtree(old);
        sv_list_copies();
        if (sv_sel >= SV_ROWS) sv_sel = SV_ROWS - 1;
        sv_toast("Copie supprimée");
      }
      sv_confirm = 0;
    } else if (pressed & SCE_CTRL_CIRCLE) sv_confirm = 0;
    return;
  }
  if ((pressed & SCE_CTRL_UP) && sv_sel > 0) --sv_sel;
  if ((pressed & SCE_CTRL_DOWN) && sv_sel < SV_ROWS - 1) ++sv_sel;
  if (pressed & SCE_CTRL_CROSS) {
    if (sv_sel == 0) {
      if (sv_cur_size < 0) sv_toast("Aucune sauvegarde à copier");
      else sv_toast(sv_backup() ? "Sauvegarde créée" : "Copie impossible (carte pleine ?)");
    } else if (sv_sel == 1) sv_toast(sv_type == SV_VITA ? "Sauvegardes PS Vita : chiffrées pour cette console, pas de synchro"
                                                        : "Synchronisation : bientôt (serveur à configurer)");
    else sv_confirm = 1;
  }
  if ((pressed & SCE_CTRL_SQUARE) && sv_sel >= 2) sv_confirm = 2;
  if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_LEFT)) { /* retour a la liste des jeux */
    sv_open = 0;
    svl_refresh_sel();
  }
}

/* Pastille d'etat : 1 = vert coche, 0 = croix rouge, -1 = gris. */
/* Pastille d'etat, discrete : cercle fin avec une coche verte, une croix rouge, ou vide (gris). */
static void sv_ring(float cx, float cy, float r, unsigned col) {
  for (float t = 0; t < 2; t += 0.7f) /* trait d'environ 2 px */
    for (int k = 0; k < 36; ++k) {
      float a0 = k * 6.2832f / 36, a1 = (k + 1) * 6.2832f / 36, rr = r - t;
      vita2d_draw_line(cx + rr * cosf(a0), cy + rr * sinf(a0), cx + rr * cosf(a1), cy + rr * sinf(a1), col);
    }
}
static void sv_badge(float cx, float cy, int st) {
  unsigned col = st > 0 ? C(60, 190, 90, 255) : st == 0 ? C(225, 70, 70, 255) : with_alpha(T.muted, 160);
  sv_ring(cx, cy, 9, col);
  for (float k = -0.7f; k <= 0.7f; k += 0.7f) {
    if (st > 0) {
      vita2d_draw_line(cx - 4.5f, cy + k, cx - 1.2f, cy + 3.5f + k, col);
      vita2d_draw_line(cx - 1.2f, cy + 3.5f + k, cx + 5.5f, cy - 4 + k, col);
    } else if (st == 0) {
      vita2d_draw_line(cx - 3.5f + k, cy - 3.5f, cx + 3.5f + k, cy + 3.5f, col);
      vita2d_draw_line(cx + 3.5f + k, cy - 3.5f, cx - 3.5f + k, cy + 3.5f, col);
    }
  }
}

static void sv_size_text(int size, char *out, int n) {
  if (size < 1024) snprintf(out, n, "%d o", size);
  else if (size < 1024 * 1024) snprintf(out, n, "%d Ko", (size + 512) / 1024);
  else snprintf(out, n, "%.1f Mo", size / (1024.0f * 1024.0f));
}

static void sv_date_text(const char *name, char *out, int n) { /* AAAAMMJJ_HHMMSS -> JJ/MM/AAAA HH:MM */
  if (strlen(name) < 13) {
    snprintf(out, n, "%s", name);
    return;
  }
  snprintf(out, n, "%.2s/%.2s/%.4s  %.2s:%.2s", name + 6, name + 4, name, name + 9, name + 11);
}

/* ======================================================================
 *  Ecran Sauvegardes (Reglages > Bibliotheque > Sauvegardes, ou SELECT > Sauvegardes... sur un jeu), comme la vue Liste :
 *  a gauche les jeux qui ont une sauvegarde, a droite le jeu choisi (jaquette, etat, actions, copies).
 *  Haut / Bas : jeu ; X ou Droite : ses actions ; O ou Gauche : retour a la liste ; O : fermer.
 * ====================================================================== */
#define SVL_MAX 256
static int svl_sel, svl_n, svl_loaded = -1;
static unsigned long long svl_moved; /* le detail d'un jeu est lu quand la selection s'arrete */
static Game *svl_games[SVL_MAX];
static signed char svl_state[SVL_MAX]; /* pastille : 1 sauvegarde, 0 pas depuis la derniere partie, -1 aucune, -2 pas encore lu */
static unsigned char svl_ncop[SVL_MAX], svl_type[SVL_MAX], svl_mark[SVL_MAX];
static volatile int svl_bulk, svl_bulk_done, svl_bulk_total, svl_bulk_saved; /* sauvegarde en masse (fil) */

static int sv_saved_state(void) { /* apres sv_find : compare la sauvegarde actuelle a la derniere copie */
  sv_current();
  sv_list_copies();
  if (sv_cur_size < 0) return -1;
  return sv_ncopies > 0 && sv_copies[0].crc == sv_cur_crc && sv_copies[0].size == sv_cur_size;
}

typedef struct {
  Game *game;
  SvSrc src[SV_MAX_SRC];
  int nsrc, type, ncopies, cur_size;
  SvCopy copies[SV_MAX_COPIES];
  char key[192], sys[40];
  unsigned cur_crc;
} SvCtx;
static void sv_ctx_get(SvCtx *c) {
  c->game = sv_game;
  memcpy(c->src, sv_src, sizeof(sv_src));
  c->nsrc = sv_nsrc;
  c->type = sv_type;
  c->ncopies = sv_ncopies;
  c->cur_size = sv_cur_size;
  memcpy(c->copies, sv_copies, sizeof(sv_copies));
  memcpy(c->key, sv_key, sizeof(sv_key));
  memcpy(c->sys, sv_sys, sizeof(sv_sys));
  c->cur_crc = sv_cur_crc;
}
static void sv_ctx_set(const SvCtx *c) {
  sv_game = c->game;
  memcpy(sv_src, c->src, sizeof(sv_src));
  sv_nsrc = c->nsrc;
  sv_type = c->type;
  sv_ncopies = c->ncopies;
  sv_cur_size = c->cur_size;
  memcpy(sv_copies, c->copies, sizeof(sv_copies));
  memcpy(sv_key, c->key, sizeof(sv_key));
  memcpy(sv_sys, c->sys, sizeof(sv_sys));
  sv_cur_crc = c->cur_crc;
}
/* Pastilles pas encore lues : quelques-unes par image (lignes affichees d'abord), sans changer le jeu affiche a droite.
 * Retourne 1 s'il en reste. */
static int svl_state_one(int first, int count);
static int svl_state_step(int first, int count) {
  unsigned long long t0 = sceKernelGetProcessTimeWide();
  int left = 1;
  while (left && sceKernelGetProcessTimeWide() - t0 < 6000ULL) /* 6 ms par image au plus : la liste reste fluide */
    left = svl_state_one(first, count) || svl_state_one(0, svl_n);
  return left;
}
static int svl_state_one(int first, int count) {
  for (int k = 0; k < count && first + k < svl_n; ++k) {
    int i = first + k;
    if (svl_state[i] != -2) continue;
    static SvCtx keep;
    sv_ctx_get(&keep);
    sv_find(svl_games[i]);
    svl_state[i] = (signed char)sv_saved_state();
    svl_ncop[i] = (unsigned char)sv_ncopies;
    sv_ctx_set(&keep);
    return 1;
  }
  return 0;
}

/* Sauvegarde en masse : les jeux coches, ou tous. Une copie seulement si la sauvegarde a change. */
static int svl_bulk_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  int any = 0;
  for (int i = 0; i < svl_n; ++i) any |= svl_mark[i];
  svl_bulk_total = 0;
  for (int i = 0; i < svl_n; ++i) svl_bulk_total += !any || svl_mark[i];
  svl_bulk_done = svl_bulk_saved = 0;
  for (int i = 0; i < svl_n; ++i) {
    if (any && !svl_mark[i]) continue;
    sv_find(svl_games[i]);
    int st = sv_saved_state();
    if (st == 0) svl_bulk_saved += sv_backup(); /* pas a jour (ou jamais copie) : nouvelle copie */
    svl_state[i] = (signed char)sv_saved_state();
    svl_ncop[i] = (unsigned char)sv_ncopies;
    svl_mark[i] = 0;
    ++svl_bulk_done;
  }
  svl_loaded = -1; /* le jeu affiche est relu */
  svl_bulk = 2;
  sceKernelExitDeleteThread(0);
  return 0;
}
static void svl_bulk_start(void) {
  svl_bulk = 1;
  SceUID th = sceKernelCreateThread("ap_sauvegardes", svl_bulk_thread, 0x10000100, 0x10000, 0, 0, NULL);
  if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
    if (th >= 0) sceKernelDeleteThread(th);
    svl_bulk = 0;
  }
}

static void svl_load(int i) {
  sv_game = svl_games[i];
  sv_find(sv_game);
  svl_state[i] = (signed char)sv_saved_state();
  svl_ncop[i] = (unsigned char)sv_ncopies;
  sv_sel = 0;
  sv_confirm = 0;
  svl_loaded = i;
}

static volatile int sv_auto_busy; /* copie automatique en cours (fil) */
static int sv_auto_wait(void);
static void svl_open_for(Game *focus) {
  if (sv_auto_wait()) return;
  svl_n = 0;
  svl_sel = 0;
  svl_open = 1; /* pendant le parcours : liste de SAVEDATA lue une seule fois */
  sv_sd_load();
  for (int i = 0; i < app_n && svl_n < SVL_MAX; ++i) {
    Game *g = &all_apps[i];
    if (!sv_game_has(g)) continue;
    if (g == focus) svl_sel = svl_n;
    svl_games[svl_n] = g;
    svl_type[svl_n] = (unsigned char)sv_type;
    svl_state[svl_n] = -2;
    sv_list_copies();
    svl_mark[svl_n] = 0;
    svl_ncop[svl_n++] = (unsigned char)sv_ncopies;
  }
  svl_loaded = -1;
  sv_open = 0;
  if (svl_n > 0) {
    svl_load(svl_sel);
    sv_open = focus != NULL; /* depuis la fiche du jeu : directement ses actions */
  }
  svl_open = 1;
}
static void svl_open_win(void) { svl_open_for(NULL); }
static void sv_open_for(Game *g) { svl_open_for(g); }

static void svl_input(unsigned pressed) {
  if (svl_bulk) return; /* sauvegarde en masse en cours */
  if ((pressed & SCE_CTRL_SQUARE) && svl_n > 0) svl_mark[svl_sel] = !svl_mark[svl_sel]; /* cocher */
  if ((pressed & SCE_CTRL_SELECT) && svl_n > 0) { /* tout cocher, ou tout decocher si tout est deja coche */
    int all = 1;
    for (int i = 0; i < svl_n; ++i) all &= svl_mark[i];
    for (int i = 0; i < svl_n; ++i) svl_mark[i] = !all;
  }
  if ((pressed & SCE_CTRL_TRIANGLE) && svl_n > 0) { /* sauvegarder les jeux coches, ou tous */
    svl_bulk_start();
    return;
  }
  int old = svl_sel;
  if ((pressed & SCE_CTRL_UP) && svl_sel > 0) --svl_sel;
  if ((pressed & SCE_CTRL_DOWN) && svl_sel < svl_n - 1) ++svl_sel;
  if (pressed & SCE_CTRL_LTRIGGER) svl_sel = svl_sel > 6 ? svl_sel - 6 : 0;
  if ((pressed & SCE_CTRL_RTRIGGER) && svl_n > 0) svl_sel = svl_sel + 6 < svl_n ? svl_sel + 6 : svl_n - 1;
  if (svl_sel != old) svl_moved = sceKernelGetProcessTimeWide();
  if ((pressed & (SCE_CTRL_CROSS | SCE_CTRL_RIGHT)) && svl_n > 0) {
    if (svl_loaded != svl_sel) svl_load(svl_sel);
    sv_open = 1;
  }
  if (pressed & SCE_CTRL_CIRCLE) svl_open = 0;
}

/* Au retour des actions du jeu : sa pastille et son nombre de copies sont mis a jour. */
static void sv_stat_forget(const Game *g);
static void svl_refresh_sel(void) {
  if (!svl_open || svl_loaded < 0) return;
  sv_stat_forget(svl_games[svl_loaded]);
  svl_state[svl_loaded] = (signed char)sv_saved_state();
  svl_ncop[svl_loaded] = (unsigned char)sv_ncopies;
}

/* Partie droite : le jeu choisi. */
/* Partie droite : le jeu choisi. Jaquette, infos et actions a cote ; les copies en dessous. */
static void sv_draw_detail(float rx, float y, float rw, float bottom) {
  const Game *g = svl_games[svl_sel];
  char buf[120], cut[100], sz[24];
  draw_thumb(g, rx + 95, y + 24, 190, 236, 1.0f);
  float ix = rx + 206, iw = rw - 206;
  int nl = draw_wrapped(ST_SEMI, (int)ix, (int)y + 44, FS_BODY, (int)iw, 2, 22, T.text, g->name);
  float iy = y + 44 + nl * 22 + 4;
  if (svl_loaded != svl_sel) {
    draw_text(ST_REG, (int)ix, (int)iy, FS_SMALL, T.muted, "Chargement...");
    return;
  }
  if (sv_cur_size >= 0) sv_size_text(sv_cur_size, sz, sizeof(sz));
  snprintf(buf, sizeof(buf), L(sv_ncopies > 1 ? "%s  ·  %s  ·  %d copies" : "%s  ·  %s  ·  %d copie"), sv_type_name(sv_type),
           sv_cur_size >= 0 ? sz : L("pas de sauvegarde"), sv_ncopies);
  fit_text(ST_REG, FS_SMALL, buf, (int)iw, cut, sizeof(cut));
  draw_text(ST_REG, (int)ix, (int)iy, FS_SMALL, T.text_soft, cut);
  int saved = sv_cur_size < 0 ? -1 : (sv_ncopies > 0 && sv_copies[0].crc == sv_cur_crc && sv_copies[0].size == sv_cur_size);
  sv_badge(ix + 9, iy + 22, saved);
  draw_text(ST_REG, (int)ix + 26, (int)iy + 28, FS_SMALL, T.text_soft, saved > 0 ? "À jour" : saved == 0 ? "Pas à jour" : "Aucune sauvegarde");
  sv_badge(ix + 9, iy + 46, -1);
  draw_wrapped(ST_REG, (int)ix + 26, (int)iy + 52, FS_SMALL, (int)iw - 26, 2, 16, T.muted,
               sv_type == SV_VITA ? "Copies pour cette console seulement" : "Synchro non configurée"); /* Vita : chiffrees */

  /* lignes : 0 creer et 1 synchroniser (a droite de la jaquette), puis les copies (sous la jaquette) */
  for (int i = 0; i < SV_ROWS; ++i) {
    float rxx, ry, rww, rh = 32;
    if (i < 2) {
      rxx = ix - 10;
      rww = iw + 10;
      ry = iy + 80 + i * 36;
    } else {
      int k = i - 2;
      rxx = rx;
      rww = rw;
      ry = y + 272 + k * 36;
      if (ry + rh > bottom) break;
    }
    int sel = sv_open && i == sv_sel;
    if (sel) round_card(rxx, ry, rww, rh, 12, T.sel_fill, T.acc, 1.0f);
    float my = ry + rh / 2;
    if (i == 0) {
      draw_set_icon(ICO_DOWNLOAD, rxx + 20, my, sel ? T.acc_text : T.text_soft);
      draw_text(sel ? ST_SEMI : ST_REG, (int)rxx + 40, (int)my + 7, FS_BODY, T.text, "Créer une sauvegarde");
    } else if (i == 1) {
      draw_set_icon(ICO_SCAN, rxx + 20, my, T.muted);
      draw_text(sel ? ST_SEMI : ST_REG, (int)rxx + 40, (int)my + 7, FS_BODY, T.muted, "Synchroniser");
    } else {
      const SvCopy *c = &sv_copies[i - 2];
      char dt[40];
      sv_date_text(c->name, dt, sizeof(dt));
      sv_size_text(c->size, sz, sizeof(sz));
      sv_badge(rxx + 20, my, sv_cur_size >= 0 && c->crc == sv_cur_crc && c->size == sv_cur_size ? 1 : -1);
      draw_text(sel ? ST_SEMI : ST_REG, (int)rxx + 40, (int)my + 7, FS_BODY, T.text, dt);
      draw_text_right(ST_REG, (int)(rxx + rww - 14), (int)my + 7, FS_SMALL, T.muted, sz);
    }
  }
  if (sv_ncopies == 0) draw_text(ST_REG, (int)rx, (int)y + 294, FS_SMALL, T.muted, "Aucune copie pour l'instant.");
}

static void svl_draw(void) {
  float w = 800, h = 430, x = (SCREEN_W - w) / 2, y = 57; /* 3 copies sous la jaquette, puis les aides */
  modal_panel(x, y, w, h, 215);
  if (svl_bulk == 2) { /* fin de la sauvegarde en masse */
    svl_bulk = 0;
    snprintf(toast_text, sizeof(toast_text), L(svl_bulk_saved > 1 ? "%d nouvelles copies" : "%d nouvelle copie"), svl_bulk_saved);
    toast_time = 3.0f;
  }
  if (!svl_bulk && svl_loaded != svl_sel && svl_n > 0 && sceKernelGetProcessTimeWide() - svl_moved > 250000ULL)
    svl_load(svl_sel);
  char buf[120];
  /* gauche : la liste */
  float lx = x + 16, lw = 300;
  draw_text(ST_SEMI, (int)lx + 8, (int)y + 40, FS_SECTION, T.text, "Sauvegardes");
  if (svl_n == 0) draw_text(ST_REG, (int)lx + 8, (int)y + 100, FS_BODY, T.muted, "Aucune sauvegarde trouvée.");
  int first = svl_sel > 4 ? svl_sel - 4 : 0;
  int pending = !svl_bulk && svl_state_step(first, 5);
  if (pending) { /* pastilles en cours de calcul : petit cercle qui tourne */
    float t = (float)(sceKernelGetProcessTimeWide() % 1000000ULL) / 1000000.0f, sx = lx + lw - 22, sy = y + 33;
    for (int k = 0; k < 8; ++k) {
      float an = (k / 8.0f + t) * 6.2832f;
      vita2d_draw_fill_circle(sx + 8 * cosf(an), sy + 8 * sinf(an), 2.0f, with_alpha(T.acc, 50 + k * 29));
    }
  }
  for (int k = 0; k < 5 && first + k < svl_n; ++k) {
    int i = first + k;
    float ry = y + 60 + k * 60, rh = 54;
    int sel = i == svl_sel;
    if (sel) round_card(lx, ry, lw, rh, 12, sv_open ? with_alpha(T.bg, 0) : T.sel_fill, sv_open ? T.card_border : T.acc, 1.0f);
    draw_thumb(svl_games[i], lx + 30, ry + 4, 42, rh - 8, 1.0f);
    fit_text(sel ? ST_SEMI : ST_REG, FS_BODY, svl_games[i]->name, (int)lw - 100, buf, sizeof(buf));
    draw_text(sel ? ST_SEMI : ST_REG, (int)lx + 62, (int)ry + 24, FS_BODY, T.text, buf);
    snprintf(buf, sizeof(buf), L(svl_ncop[i] > 1 ? "%s  ·  %d copies" : "%s  ·  %d copie"), sv_type_name(svl_type[i]),
             svl_ncop[i]);
    draw_text(ST_REG, (int)lx + 62, (int)ry + 44, FS_SMALL, T.muted, buf);
    if (svl_state[i] != -2) sv_badge(lx + lw - 22, ry + rh / 2, svl_state[i]);
    if (svl_mark[i]) { /* coche : sauvegarde en masse */
      round_rect(lx + 4, ry + 4, 18, 18, 5, T.acc);
      vita2d_draw_line(lx + 8, ry + 13, lx + 11.5f, ry + 17, C(255, 255, 255, 255));
      vita2d_draw_line(lx + 11.5f, ry + 17, lx + 18, ry + 9, C(255, 255, 255, 255));
    }
  }
  fill_rect(x + 330, y + 24, 1, h - 48, T.card_border);

  /* droite : le jeu choisi */
  float rx = x + 348, rw = w - 348 - 20;
  if (svl_bulk) { /* sauvegarde en masse : progression a la place du jeu */
    snprintf(buf, sizeof(buf), L("Sauvegarde en cours... %d / %d"), svl_bulk_done, svl_bulk_total);
    draw_text(ST_SEMI, (int)rx, (int)y + 90, FS_BODY, T.text, buf);
    float f = svl_bulk_total ? (float)svl_bulk_done / svl_bulk_total : 0;
    round_rect(rx, y + 106, rw - 20, 8, 4, with_alpha(T.text, 40));
    if (f > 0) round_rect(rx, y + 106, (rw - 20) * f, 8, 4, T.acc);
  } else if (svl_n > 0) {
    sv_draw_detail(rx, y, rw, y + h - 46);
  }
  float hy = y + h - 20;
  if (sv_open && sv_confirm && sv_sel >= 2) { /* confirmation sur la ligne d'aide */
    char q[96], dt[40];
    sv_date_text(sv_copies[sv_sel - 2].name, dt, sizeof(dt));
    snprintf(q, sizeof(q), L(sv_confirm == 1 ? "Restituer la copie du %s ?" : "Supprimer la copie du %s ?"), dt);
    draw_text(ST_SEMI, (int)rx, (int)(hy - 26), FS_BODY, T.text, q);
    draw_hints((int)rx, (int)hy, FS_SMALL, T.muted, "X Confirmer;O Annuler");
  } else if (sv_open) {
    draw_hints((int)rx, (int)hy, FS_SMALL, T.muted, sv_sel >= 2 ? "X Restituer;S Supprimer la copie;O Retour" : "X Valider;O Retour");
  } else {
    int any = 0;
    for (int i = 0; i < svl_n; ++i) any |= svl_mark[i];
    draw_hints((int)lx + 8, (int)hy, FS_SMALL, T.muted,
               any ? "S Cocher;E Tout;T Sauvegarder la sélection;O Fermer" : "S Cocher;E Tout;T Tout sauvegarder;O Fermer");
  }
}

/* ---- Etat "a jour" de chaque jeu, garde en memoire : la sauvegarde n'est lue qu'une fois par jeu et par session.
 * shortcut: pas relu apres une partie si Area Play n'a pas redemarre, a revoir si on revient d'un jeu sans relance ---- */
static signed char sv_stat[MAX_TOTAL]; /* 0 inconnu, 1 pas de sauvegarde, 2 a jour, 3 pas a jour */
static void sv_stat_forget(const Game *g) {
  if (g >= all_apps && g < all_apps + MAX_TOTAL) sv_stat[g - all_apps] = 0;
}
static int sv_status(Game *g) {
  if (!(g >= all_apps && g < all_apps + MAX_TOTAL)) return 1;
  signed char *c = &sv_stat[g - all_apps];
  char key[24], v[2];
  snprintf(key, sizeof(key), "sv:%s", g->id); /* dernier etat connu (custom.txt) : affiche tout de suite, meme avant la lecture */
  if (*c == 0 && !svl_open && !sv_auto_busy) { /* l'ecran Sauvegardes ouvert utilise sv_* : pas de lecture en meme temps */
    int st = sv_game_has(g) ? sv_saved_state() : -1;
    *c = (signed char)(st < 0 ? 1 : st ? 2 : 3);
    const char *k = custom_get(key);
    if (!k || k[0] != '0' + *c) {
      v[0] = (char)('0' + *c); v[1] = 0;
      custom_set(key, *c == 1 ? NULL : v);
      custom_save();
    }
  }
  if (*c == 0) {
    const char *k = custom_get(key);
    return k && k[0] >= '1' && k[0] <= '3' ? k[0] - '0' : 0;
  }
  return *c;
}

/* ---- Copie automatique au retour d'un jeu : dans un fil, pour ne pas bloquer l'ecran de demarrage ----
 * Pendant la copie (sv_auto_busy), rien d'autre n'utilise sv_* : pas de pastille, pas d'ecran Sauvegardes, pas de lancement. */
static Game *sv_auto_game;
static int sv_auto_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  Game *g = sv_auto_game;
  if (sv_game_has(g) && sv_saved_state() == 0 && sv_backup()) sv_toast("Sauvegarde copiée automatiquement");
  sv_stat_forget(g);
  sv_auto_busy = 0;
  sceKernelExitDeleteThread(0);
  return 0;
}
static float g_intro; /* main.c : fondu de l'ecran de demarrage */
static void sv_auto_backup(void) { /* appele chaque image : demarre la copie 3 s apres l'ouverture */
  static float wait = 3.0f;
  if (!sv_last_id[0] || g_intro > 0.0f || (wait -= 1.0f / 60.0f) > 0.0f) return;
  Game *g = NULL;
  for (int i = 0; sv_last_id[0] && i < app_n; ++i)
    if (strcmp(all_apps[i].id, sv_last_id) == 0) g = &all_apps[i];
  sv_last_id[0] = 0;
  if (!g) return;
  sv_auto_game = g;
  sv_auto_busy = 1;
  SceUID th = sceKernelCreateThread("ap_copie_auto", sv_auto_thread, 191, 0x10000, 0, 0, NULL); /* priorite la plus basse */
  if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
    if (th >= 0) sceKernelDeleteThread(th);
    sv_auto_busy = 0;
  }
}
static int sv_auto_wait(void) { /* 1 (et message) si la copie automatique n'est pas finie */
  if (sv_auto_busy) sv_toast("Copie de la sauvegarde en cours...");
  return sv_auto_busy;
}

/* ---- Au lancement : "une sauvegarde plus recente a ete trouvee" (Partage) ---- */
static int svp_open;
static Game *svp_game;
static int svp_check(Game *g) {
  if (!g || svl_open || !sv_game_has(g) || !sv_share_newer()) return 0;
  svp_game = g;
  svp_open = 1;
  return 1;
}
static void svp_input(unsigned pressed) {
  if (pressed & SCE_CTRL_CROSS) { /* restituer puis jouer */
    svp_open = 0;
    sv_find(svp_game);
    if (!sv_share_restore()) {
      sv_toast("Restitution impossible");
      return;
    }
    sv_stat_forget(svp_game);
    try_launch_now(svp_game);
  } else if (pressed & SCE_CTRL_CIRCLE) { /* garder la sienne et jouer */
    svp_open = 0;
    try_launch_now(svp_game);
  } else if (pressed & SCE_CTRL_TRIANGLE) svp_open = 0; /* ne pas lancer */
}
static void draw_memcard_sync(float cx, float cy, unsigned col);
static void svp_draw(void) {
  float w = 560, h = 230, x = (SCREEN_W - w) / 2, y = 150;
  modal_panel(x, y, w, h, 200);
  draw_memcard_sync(x + 44, y + 50, T.acc_text);
  draw_text(ST_SEMI, (int)x + 72, (int)y + 58, FS_SECTION, T.text, "Sauvegarde plus récente");
  char cut[96];
  fit_text(ST_REG, FS_BODY, svp_game ? svp_game->name : "", (int)w - 56, cut, sizeof(cut));
  draw_text(ST_SEMI, (int)x + 28, (int)y + 102, FS_BODY, T.acc_text, cut);
  draw_wrapped(ST_REG, (int)x + 28, (int)y + 134, FS_BODY, (int)w - 56, 2, 26, T.text_soft,
               L("Une sauvegarde plus récente a été trouvée dans le Partage. Voulez-vous la restituer ?"));
  draw_hints((int)x + 28, (int)(y + h - 20), FS_SMALL, T.muted, "X Restituer et jouer;O Garder la mienne;T Annuler");
}

/* Petite carte memoire (contour, coin coupe, contacts). */
static void draw_memcard(float cx, float cy, unsigned col) {
  float l = cx - 6, r = cx + 6, t = cy - 8, b = cy + 8;
  for (float k = 0; k < 1.5f; k += 0.75f) {
    vita2d_draw_line(l + k, t + 4, l + k, b - k, col);
    vita2d_draw_line(l + k, b - k, r - k, b - k, col);
    vita2d_draw_line(r - k, b - k, r - k, t + k, col);
    vita2d_draw_line(r - k, t + k, l + 4, t + k, col);
    vita2d_draw_line(l + 4, t + k, l + k, t + 4, col);
  }
  for (int i = 0; i < 3; ++i) fill_rect(cx - 3.5f + i * 3, cy + 1, 1.5f, 4, col);
}

/* Cylindre de stockage (dossiers du Stockage). */
static void draw_cylinder(float cx, float cy, unsigned col) { /* trait double, comme la carte memoire */
  for (float t = 0; t < 1.5f; t += 0.75f) {
    float rx = 7 - t, ry = 2.5f - t * 0.4f;
    for (int k = 0; k < 24; ++k) {
      float a0 = k * 6.2832f / 24, a1 = (k + 1) * 6.2832f / 24;
      for (int e = 0; e < 3; ++e) { /* haut, milieu (moitie avant), bas (moitie avant) */
        float ey = cy - 6 + e * 6;
        if (e > 0 && a0 > 3.1416f) continue;
        vita2d_draw_line(cx + rx * cosf(a0), ey + ry * sinf(a0), cx + rx * cosf(a1), ey + ry * sinf(a1), col);
      }
    }
    vita2d_draw_line(cx - rx, cy - 6, cx - rx, cy + 6, col);
    vita2d_draw_line(cx + rx, cy - 6, cx + rx, cy + 6, col);
  }
}

/* Carte memoire et pastille d'etat (comme l'ecran Sauvegardes) : coche verte "A jour", croix rouge "Pas a jour".
 * Seulement si le jeu a une sauvegarde. 1 si dessine. */
static int draw_save_state(Game *g, float x, float y, float alpha) {
  int st = g ? sv_status(g) : 1;
  if (st < 2) return 0;
  draw_memcard(x + 8, y - 5, fade(T.muted, alpha));
  draw_text(ST_REG, (int)x + 24, (int)y, FS_SMALL, fade(st == 2 ? C(60, 190, 90, 255) : C(225, 70, 70, 255), alpha),
            st == 2 ? "À jour" : "Pas à jour");
  return 1;
}

/* Icone Sauvegardes (Reglages) : carte memoire et deux fleches en cercle en haut a droite
 * (celle du haut pointe a gauche, celle du bas a droite). */
static void sv_arrow_head(float x, float y, float dx, float dy, unsigned col) { /* petite pointe pleine */
  float tx = x + dx * 1.5f, ty = y + dy * 1.5f, px = -dy * 1.3f, py = dx * 1.3f;
  for (float t = 0; t <= 1.0f; t += 0.125f)
    vita2d_draw_line(tx, ty, x - px + 2 * px * t, y - py + 2 * py * t, col);
}
static void draw_memcard_sync(float cx, float cy, unsigned col) {
  draw_memcard(cx - 1, cy + 2, col);
  float ax = cx + 10, ay = cy - 8, r = 4.5f;
  for (int i = 0; i < 8; ++i) { /* deux arcs de 140 degres : haut (200 a 340) et bas (20 a 160) */
    float a0 = 3.4907f + i * 0.3054f, a1 = a0 + 0.3054f, b0 = 0.3491f + i * 0.3054f, b1 = b0 + 0.3054f;
    vita2d_draw_line(ax + r * cosf(a0), ay + r * sinf(a0), ax + r * cosf(a1), ay + r * sinf(a1), col);
    vita2d_draw_line(ax + r * cosf(b0), ay + r * sinf(b0), ax + r * cosf(b1), ay + r * sinf(b1), col);
  }
  sv_arrow_head(ax + r * cosf(3.4907f), ay + r * sinf(3.4907f), -0.34f, 0.94f, col); /* haut : vers la gauche */
  sv_arrow_head(ax + r * cosf(0.3491f), ay + r * sinf(0.3491f), 0.34f, -0.94f, col); /* bas : vers la droite */
}
