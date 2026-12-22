/* Area Play - Stockage (Reglages > Systeme > Stockage). Partie de main.c (incluse par lui, ne pas compiler seule). */
/* ======================================================================
 *  1. Les memoires (ux0, ur0, uma0, imc0) : place libre ; X ouvre la memoire choisie.
 *  2. Ses dossiers, du plus gros au plus petit ; X entre dans un dossier, O remonte.
 *  Les tailles sont calculees dans un fil (beaucoup de fichiers : quelques secondes), ligne par ligne.
 * ====================================================================== */
#define STO_MAX 256
static const char *sto_devs[4] = {"ux0:", "ur0:", "uma0:", "imc0:"};
static long long sto_dev_max[4], sto_dev_free[4];
typedef struct {
  char name[64];
  long long size; /* -1 = pas encore calcule */
  int dir;
} StoEnt;
static StoEnt sto_ents[STO_MAX];
static volatile int sto_n, sto_busy, sto_cancel;
static int sto_open, sto_sel, sto_done;
static char sto_path[200]; /* "" = liste des memoires */
/* Tailles deja calculees : revenir dans un dossier ne relance pas le calcul (jusqu'a la fermeture). */
#define STO_CACHE 40 /* deux memoires et leurs dossiers (environ 20 Ko chacun) */
static struct {
  char path[200];
  int n;
  StoEnt ents[STO_MAX];
} sto_cache[STO_CACHE];
static int sto_cache_next;
/* Racine d'une memoire : seulement jeux, sauvegardes et donnees des applis (pas les dossiers du systeme). */
/* Racine d'une memoire : seulement ce que l'utilisateur gere (jeux, patchs, DLC, sauvegardes, VPK), jamais les
 * dossiers du systeme ni des plugins (seplugins, bgdl, tai...). Chemins relatifs a la memoire. */
static const char *sto_cats[] = {"app", "patch", "addcont", "pspemu/ISO", "pspemu/PSP/GAME", "pspemu/PSP/SAVEDATA",
                                 "user/00/savedata", "roms"};
#define STO_NCATS ((int)(sizeof(sto_cats) / sizeof(sto_cats[0])))
static const char *sto_rel(const char *path) { /* "ux0:pspemu/ISO" -> "pspemu/ISO" */
  const char *c = strchr(path, ':');
  return c ? c + 1 : path;
}
static int sto_is_cat(const char *rel) {
  for (int i = 0; i < STO_NCATS; ++i)
    if (!strcmp(rel, sto_cats[i])) return 1;
  return 0;
}
/* Dossier courant : 0 racine, 1 categorie, 2 systeme de roms (roms/<systeme>), 3 autre (on n'y va pas). */
static int sto_level(void) {
  const char *r = sto_rel(sto_path);
  if (!r[0]) return 0;
  if (sto_is_cat(r)) return 1;
  if (!strncmp(r, "roms/", 5) && !strchr(r + 5, '/')) return 2;
  return 3;
}

static void sto_dev_info(void) {
  for (int i = 0; i < 4; ++i) {
    struct {
      SceOff max_size, free_size;
      SceSize cluster;
      void *unk;
    } info;
    memset(&info, 0, sizeof(info));
    sto_dev_max[i] = sto_dev_free[i] = -1;
    if (sceIoDevctl(sto_devs[i], 0x3001, NULL, 0, &info, sizeof(info)) >= 0 && info.max_size > 0) {
      sto_dev_max[i] = info.max_size;
      sto_dev_free[i] = info.free_size;
    }
  }
}

static long long sto_dir_size(const char *path) {
  long long t = 0;
  SceUID d = sceIoDopen(path);
  if (d < 0) return 0;
  SceIoDirent e;
  for (;;) {
    if (sto_cancel) break;
    memset(&e, 0, sizeof(e));
    if (sceIoDread(d, &e) <= 0) break;
    if (e.d_name[0] == '.') continue;
    if (SCE_S_ISDIR(e.d_stat.st_mode)) {
      char p[256];
      snprintf(p, sizeof(p), "%s/%s", path, e.d_name);
      t += sto_dir_size(p);
    } else {
      t += e.d_stat.st_size;
    }
  }
  sceIoDclose(d);
  return t;
}

static int sto_cmp(const void *a, const void *b) {
  long long x = ((const StoEnt *)a)->size, y = ((const StoEnt *)b)->size;
  return x < y ? 1 : x > y ? -1 : 0;
}


static void sto_join(const char *base, const char *name, char *out, int n) {
  snprintf(out, n, "%s%s%s", base, base[strlen(base) - 1] == ':' ? "" : "/", name);
}

static void sto_cache_put(const char *path, const StoEnt *e, int n) {
  int c = -1;
  for (int k = 0; k < STO_CACHE && c < 0; ++k) /* meme dossier : sa place est reprise (pas de doublon qui chasse les autres) */
    if (!strcmp(sto_cache[k].path, path)) c = k;
  if (c < 0) c = sto_cache_next++ % STO_CACHE;
  snprintf(sto_cache[c].path, sizeof(sto_cache[c].path), "%s", path);
  sto_cache[c].n = n;
  memcpy(sto_cache[c].ents, e, sizeof(StoEnt) * n);
}

/* Liste un dossier dans out et calcule la taille de chaque element ; le resultat est garde en memoire.
 * Racine d'une memoire : dossiers utiles seulement, et chacun est liste de la meme facon (y entrer est immediat). */
static long long sto_scan(const char *path, StoEnt *out, volatile int *n, int root) {
  *n = 0;
  if (root) { /* categories qui existent sur cette memoire */
    for (int i = 0; i < STO_NCATS && *n < STO_MAX; ++i) {
      char p[256];
      SceIoStat st;
      sto_join(path, sto_cats[i], p, sizeof(p));
      if (sceIoGetstat(p, &st) < 0 || !SCE_S_ISDIR(st.st_mode)) continue;
      snprintf(out[*n].name, sizeof(out[0].name), "%s", sto_cats[i]);
      out[*n].dir = 1;
      out[*n].size = -1;
      ++*n;
    }
  }
  SceUID d = sceIoDopen(path);
  if (d >= 0) {
    SceIoDirent e;
    for (;;) {
      memset(&e, 0, sizeof(e));
      if (sceIoDread(d, &e) <= 0 || *n >= STO_MAX) break;
      if (e.d_name[0] == '.') continue;
      if (root && (SCE_S_ISDIR(e.d_stat.st_mode) || !ends_with_ci(e.d_name, ".vpk"))) continue; /* racine : VPK seulement */
      StoEnt *s = &out[*n];
      snprintf(s->name, sizeof(s->name), "%.63s", e.d_name);
      s->dir = SCE_S_ISDIR(e.d_stat.st_mode);
      s->size = s->dir ? -1 : e.d_stat.st_size;
      ++*n;
    }
    sceIoDclose(d);
  }
  long long total = 0;
  for (int i = 0; i < *n && !sto_cancel; ++i) {
    if (out[i].dir) {
      char p[256];
      sto_join(path, out[i].name, p, sizeof(p));
      if (root) {
        static StoEnt sub[STO_MAX];
        static volatile int sn;
        out[i].size = sto_scan(p, sub, &sn, 0);
      } else {
        out[i].size = sto_dir_size(p);
      }
    }
    total += out[i].size;
  }
  if (!sto_cancel) {
    qsort(out, *n, sizeof(StoEnt), sto_cmp);
    sto_cache_put(path, out, *n);
  }
  return total;
}

static int sto_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  sto_scan(sto_path, sto_ents, &sto_n, sto_path[strlen(sto_path) - 1] == ':');
  sto_done = !sto_cancel;
  sto_busy = 0;
  sceKernelExitDeleteThread(0);
  return 0;
}

/* ---- Suppression (carre) : double confirmation ----
 * ux0:app/<ID> : jeu desinstalle par le systeme (bulle et LiveArea retirees), ses patchs et DLC supprimes,
 * ses sauvegardes gardees. Ailleurs (copie d'un jeu sur une autre carte, ISO, ROM, dossier) : fichiers supprimes.
 * Jamais : ur0, la racine d'une memoire, Area Play et son Updater, VitaShell, Adrenaline, molecularShell. */
static int sto_confirm;            /* 0 rien, 1 premiere question, 2 confirmation finale */
static volatile int sto_deleting;  /* 1 = suppression en cours (fil), 2 = finie ok, -1 = echec */
static int sto_rescan_req;         /* la bibliotheque doit etre relue (main.c) */
static char sto_del_path[256], sto_del_id[16];

static int sto_can_delete(int i) {
  if (!sto_path[0] || i < 0 || i >= sto_n || !strncmp(sto_path, "ur0:", 4)) return 0;
  int lv = sto_level();
  if (lv == 0 && sto_ents[i].dir) return 0;                 /* racine : seulement les fichiers VPK */
  if (lv == 3 || (lv == 1 && !strcmp(sto_rel(sto_path), "roms"))) return 0; /* les dossiers de systemes : non */
  static const char *keep[] = {"ARPL00001", "ARPL00002", "VITASHELL", "PSPEMUCFW", "MLCL00001", VF_DATA_NAME};
  for (int k = 0; k < (int)(sizeof(keep) / sizeof(keep[0])); ++k)
    if (!strcasecmp(sto_ents[i].name, keep[k])) return 0;
  return strncmp(sto_ents[i].name, "NPXS", 4) != 0; /* applis du systeme */
}

/* Journal des suppressions, jamais efface (log.txt l'est a chaque scan) : date, chemin, resultat. */
static void sto_journal(int ok, int code) {
  SceUID f = sceIoOpen(DATA_DIR "/suppressions.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
  if (f < 0) return;
  SceDateTime t;
  memset(&t, 0, sizeof(t));
  sceRtcGetCurrentClockLocalTime(&t);
  char l[360];
  int n = snprintf(l, sizeof(l), "%04d-%02d-%02d %02d:%02d | %s | %s%s | %s %08X\n", t.year, t.month, t.day, t.hour,
                   t.minute, sto_del_id[0] ? "desinstallation" : "suppression", sto_del_path,
                   sto_del_id[0] ? " (patch et DLC aussi)" : "", ok ? "ok" : "echec", (unsigned)code);
  if (n > 0) sceIoWrite(f, l, n < (int)sizeof(l) ? n : (int)sizeof(l) - 1);
  sceIoClose(f);
}

static int sto_del_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  int ok = 1, code = 0;
  if (sto_del_id[0]) { /* jeu installe : par l'installateur du systeme */
    int r = promoter_load(), st = 1;
    if (r >= 0) r = scePromoterUtilityInit();
    if (r >= 0) {
      r = scePromoterUtilityDeletePkg(sto_del_id);
      for (int k = 0; r >= 0 && k < 600; ++k) { /* 60 s au plus */
        if (scePromoterUtilityGetState(&st) < 0 || st == 0) break;
        sceKernelDelayThread(100 * 1000);
      }
      scePromoterUtilityExit();
    }
    char l[96];
    snprintf(l, sizeof(l), "stockage : desinstallation %s %08X", sto_del_id, (unsigned)r);
    log_line(l);
    code = r;
    ok = r >= 0 && !file_exists(sto_del_path);
    if (ok) {
      char p[64];
      snprintf(p, sizeof(p), "ux0:patch/%s", sto_del_id);
      tool_rmtree(p);
      snprintf(p, sizeof(p), "ux0:addcont/%s", sto_del_id);
      tool_rmtree(p);
    }
  } else {
    SceIoStat st;
    if (sceIoGetstat(sto_del_path, &st) >= 0 && SCE_S_ISDIR(st.st_mode)) tool_rmtree(sto_del_path);
    else sceIoRemove(sto_del_path);
    ok = sceIoGetstat(sto_del_path, &st) < 0;
  }
  sto_journal(ok, code);
  sto_deleting = ok ? 2 : -1;
  sceKernelExitDeleteThread(0);
  return 0;
}

static void sto_delete_start(void) {
  sto_join(sto_path, sto_ents[sto_sel].name, sto_del_path, sizeof(sto_del_path));
  sto_del_id[0] = 0;
  if (!strcmp(sto_path, "ux0:app")) snprintf(sto_del_id, sizeof(sto_del_id), "%.15s", sto_ents[sto_sel].name);
  sto_deleting = 1;
  SceUID th = sceKernelCreateThread("ap_suppr", sto_del_thread, 0x10000100, 0x10000, 0, 0, NULL);
  if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
    if (th >= 0) sceKernelDeleteThread(th);
    sto_deleting = -1;
  }
}

/* Fin de la suppression (appele a chaque image) : la ligne disparait, les tailles des dossiers parents sont a refaire. */
static void sto_cache_forget(const char *path, long long size);
static void sto_poll(void) {
  if (sto_deleting < 2 && sto_deleting != -1) return;
  int ok = sto_deleting == 2;
  sto_deleting = 0;
  snprintf(toast_text, sizeof(toast_text), "%s", L(ok ? "Supprimé" : "Suppression impossible"));
  toast_time = 2.5f;
  if (!ok) return;
  long long sto_del_size = sto_sel < sto_n && sto_ents[sto_sel].size > 0 ? sto_ents[sto_sel].size : 0;
  if (sto_sel < sto_n) {
    memmove(&sto_ents[sto_sel], &sto_ents[sto_sel + 1], sizeof(StoEnt) * (sto_n - sto_sel - 1));
    --sto_n;
    if (sto_sel >= sto_n && sto_sel > 0) --sto_sel;
  }
  sto_cache_forget(sto_del_path, sto_del_size); /* les dossiers parents perdent sa taille, sans recalcul */
  sto_cache_put(sto_path, sto_ents, sto_n);
  sto_dev_info();
  if (!strncmp(sto_del_path, "ux0:app/", 8) || strstr(sto_del_path, "pspemu/ISO/") || strstr(sto_del_path, "pspemu/PSP/GAME/") ||
      !strncmp(sto_del_path, "ux0:roms/", 9))
    sto_rescan_req = 1; /* jeu, ISO ou ROM retire : bibliotheque relue en quittant (pas pour sauvegardes, patchs, DLC, VPK) */
}

/* Element supprime : retire des dossiers gardes en memoire (lui et son contenu), et sa taille est enlevee
 * de chaque dossier parent. Ainsi rien n'est recalcule apres une suppression. */
static void sto_cache_forget(const char *path, long long size) {
  int pl = (int)strlen(path);
  for (int c = 0; c < STO_CACHE; ++c) {
    const char *cp = sto_cache[c].path;
    if (!cp[0]) continue;
    if (!strncmp(cp, path, pl) && (cp[pl] == 0 || cp[pl] == '/')) { /* l'element lui-meme ou un de ses dossiers */
      sto_cache[c].path[0] = 0;
      continue;
    }
    int cl = (int)strlen(cp);
    if (strncmp(path, cp, cl) != 0) continue;
    const char *rest = path + cl; /* "ux0:" + "app/X" ou "ux0:app" + "/X" */
    if (cp[cl - 1] != ':') {
      if (*rest != '/') continue;
      ++rest;
    }
    char child[64];
    int k = 0;
    while (rest[k] && rest[k] != '/' && k < 63) child[k] = rest[k], ++k;
    child[k] = 0;
    for (int i = 0; i < sto_cache[c].n; ++i)
      if (!strcmp(sto_cache[c].ents[i].name, child) && sto_cache[c].ents[i].size >= size) {
        sto_cache[c].ents[i].size -= size;
        qsort(sto_cache[c].ents, sto_cache[c].n, sizeof(StoEnt), sto_cmp);
        break;
      }
  }
}

static void sto_stop(void) {
  sto_cancel = 1;
  while (sto_busy) sceKernelDelayThread(2000); /* le fil voit l'annulation a la ligne suivante */
}

/* Ouvre un dossier (ou la liste des memoires avec ""). */
static void sto_go(const char *path) {
  sto_stop();
  snprintf(sto_path, sizeof(sto_path), "%s", path);
  sto_sel = 0;
  sto_n = 0;
  sto_done = 0;
  if (!path[0]) {
    sto_dev_info();
    return;
  }
  for (int c = 0; c < STO_CACHE; ++c)
    if (sto_cache[c].path[0] && !strcmp(sto_cache[c].path, path)) { /* deja calcule */
      memcpy(sto_ents, sto_cache[c].ents, sizeof(StoEnt) * sto_cache[c].n);
      sto_n = sto_cache[c].n;
      sto_done = 1;
      return;
    }
  sto_cancel = 0;
  sto_busy = 1;
  SceUID th = sceKernelCreateThread("ap_stockage", sto_thread, 0x10000100, 0x10000, 0, 0, NULL);
  if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
    if (th >= 0) sceKernelDeleteThread(th);
    sto_busy = 0;
  }
}

static void sto_open_win(void) {
  for (int c = 0; c < STO_CACHE; ++c) sto_cache[c].path[0] = 0; /* chaque ouverture : tailles recalculees, donc a jour */
  sto_open = 1;
  sto_go("");
}

static int sto_rows(void) {
  if (sto_path[0]) return sto_n;
  int n = 0;
  for (int i = 0; i < 4; ++i) n += sto_dev_max[i] > 0;
  return n;
}
static int sto_dev_at(int k) { /* k-ieme memoire presente */
  for (int i = 0; i < 4; ++i)
    if (sto_dev_max[i] > 0 && k-- == 0) return i;
  return 0;
}

static void sto_input(unsigned pressed) {
  if (sto_deleting) return;
  if (sto_confirm) {
    if (pressed & SCE_CTRL_CROSS) {
      if (sto_confirm == 1) sto_confirm = 2;
      else {
        sto_confirm = 0;
        sto_delete_start();
      }
    } else if (pressed & SCE_CTRL_CIRCLE) sto_confirm = 0;
    return;
  }
  if ((pressed & SCE_CTRL_SQUARE) && sto_done && sto_can_delete(sto_sel)) {
    sto_confirm = 1;
    return;
  }
  int n = sto_rows();
  if ((pressed & SCE_CTRL_UP) && sto_sel > 0) --sto_sel;
  if ((pressed & SCE_CTRL_DOWN) && sto_sel < n - 1) ++sto_sel;
  if (pressed & SCE_CTRL_LTRIGGER) sto_sel = sto_sel > 8 ? sto_sel - 8 : 0;
  if ((pressed & SCE_CTRL_RTRIGGER) && n > 0) sto_sel = sto_sel + 8 < n ? sto_sel + 8 : n - 1;
  if ((pressed & SCE_CTRL_CROSS) && n > 0) {
    if (!sto_path[0]) sto_go(sto_devs[sto_dev_at(sto_sel)]);
    else if (sto_sel < sto_n && sto_ents[sto_sel].dir &&
             (sto_level() == 0 || (sto_level() == 1 && !strcmp(sto_rel(sto_path), "roms")))) { /* pas dans un jeu */
      char p[200];
      sto_join(sto_path, sto_ents[sto_sel].name, p, sizeof(p));
      sto_go(p);
    }
  }
  if (pressed & SCE_CTRL_CIRCLE) {
    if (!sto_path[0]) {
      sto_open = 0;
    } else { /* remonter : systeme de roms -> roms ; categorie -> racine ; racine -> memoires */
      char up[200];
      snprintf(up, sizeof(up), "%s", sto_path);
      int lv = sto_level();
      if (lv == 0) up[0] = 0;
      else if (lv == 2) *strrchr(up, '/') = 0;
      else {
        char *c = strchr(up, ':');
        if (c) c[1] = 0;
      }
      sto_go(up);
    }
  }
}

static void sto_size_text(long long b, char *out, int n) {
  if (b < 0) snprintf(out, n, "...");
  else if (b >= 1024LL * 1024 * 1024) snprintf(out, n, "%.1f Go", b / (1024.0 * 1024 * 1024));
  else if (b >= 1024 * 1024) snprintf(out, n, "%d Mo", (int)(b / (1024 * 1024)));
  else snprintf(out, n, "%d Ko", (int)(b / 1024));
}

/* Nom lisible : jeu de la bibliotheque (dossiers ux0:app/<ID>...), ou dossier connu de la Vita. */
static const Game *sto_game(const char *name) { /* dossier ux0:app/<ID> d'un jeu de la bibliotheque */
  for (int i = 0; i < app_n; ++i)
    if (!strcmp(all_apps[i].id, name)) return &all_apps[i];
  return NULL;
}
static const char *sto_label(const char *name) {
  for (int i = 0; i < app_n; ++i)
    if (!strcmp(all_apps[i].id, name)) return all_apps[i].name;
  static const char *known[][2] = {
      {"app", "Jeux et applis PS Vita"}, {"patch", "Patchs"}, {"addcont", "DLC"}, {"pspemu/ISO", "Jeux PSP (ISO)"},
      {"pspemu/PSP/GAME", "Jeux PSP et PS1 (EBOOT)"}, {"pspemu/PSP/SAVEDATA", "Sauvegardes PSP et PS1"},
      {"user/00/savedata", "Sauvegardes PS Vita"}, {"roms", "Jeux rétro"}};
  for (int i = 0; i < (int)(sizeof(known) / sizeof(known[0])); ++i)
    if (!strcmp(known[i][0], name)) return L(known[i][1]);
  return name;
}

static void sto_draw(void) {
  float x = 120, y = 36, w = 720, h = 470;
  modal_panel(x, y, w, h, 215);
  draw_text(ST_SEMI, (int)x + 28, (int)y + 44, FS_SECTION, T.text, "Stockage");
  char a[32], b[32], line[200];
  float ox = x + 28, ow = w - 56;
  if (!sto_path[0]) { /* les memoires */
    draw_text(ST_REG, (int)ox, (int)y + 72, FS_BODY, T.muted, "Choisis une mémoire pour voir ses dossiers.");
    for (int k = 0, n = sto_rows(); k < n; ++k) {
      int i = sto_dev_at(k);
      float ry = y + 92 + k * 64, rh = 56;
      int sel = k == sto_sel;
      if (sel) round_card(ox, ry, ow, rh, 12, T.sel_fill, T.acc, 1.0f); /* cadre : seulement la memoire choisie */
      long long used = sto_dev_max[i] - sto_dev_free[i];
      sto_size_text(sto_dev_free[i], a, sizeof(a));
      sto_size_text(sto_dev_max[i], b, sizeof(b));
      snprintf(line, sizeof(line), L("%s libres sur %s"), a, b);
      draw_memcard(ox + 30, ry + 20, sel ? T.acc_text : T.text_soft);
      draw_text(ST_SEMI, (int)ox + 48, (int)ry + 24, FS_BODY, T.text, sto_devs[i]);
      draw_text_right(ST_REG, (int)(ox + ow - 18), (int)ry + 24, FS_SMALL, T.text_soft, line);
      float frac = (float)used / (float)sto_dev_max[i];
      round_rect(ox + 18, ry + 36, ow - 36, 8, 4, with_alpha(T.text, 40));
      if (frac > 0.0f) round_rect(ox + 18, ry + 36, (ow - 36) * (frac > 1 ? 1 : frac), 8, 4, frac > 0.9f ? C(235, 64, 64, 255) : T.acc);
    }
    draw_hints((int)ox, (int)(y + h - 18), FS_SMALL, T.muted, "X Ouvrir;O Fermer");
    return;
  }
  /* un dossier : ses elements du plus gros au plus petit */
  fit_text(ST_REG, FS_BODY, sto_path, (int)ow, line, sizeof(line));
  draw_text(ST_REG, (int)ox, (int)y + 72, FS_BODY, T.muted, line);
  long long total = 0, top = 1;
  for (int i = 0; i < sto_n; ++i)
    if (sto_ents[i].size > 0) {
      total += sto_ents[i].size;
      if (sto_ents[i].size > top) top = sto_ents[i].size;
    }
  if (sto_done) {
    sto_size_text(total, a, sizeof(a));
    snprintf(line, sizeof(line), L("Total : %s"), a);
    draw_text_right(ST_SEMI, (int)(ox + ow), (int)y + 44, FS_BODY, T.text, line);
  } else { /* roue qui tourne pendant le calcul */
    float t = (float)(sceKernelGetProcessTimeWide() % 1000000ULL) / 1000000.0f;
    float sx = ox + ow - 10, sy = y + 38;
    for (int k = 0; k < 8; ++k) {
      float an = (k / 8.0f + t) * 6.2832f; /* sens des aiguilles d'une montre */
      int al = 50 + k * 29; /* queue qui s'efface */
      vita2d_draw_fill_circle(sx + 9 * cosf(an), sy + 9 * sinf(an), 2.2f, with_alpha(T.acc, al));
    }
    draw_text_right(ST_REG, (int)(ox + ow - 28), (int)y + 44, FS_SMALL, T.muted, "Calcul des tailles...");
  }
  if (sto_n == 0 && !sto_busy) draw_text(ST_REG, (int)ox, (int)y + 130, FS_BODY, T.muted, "Dossier vide.");
  int first = sto_sel > 7 ? sto_sel - 7 : 0;
  for (int k = 0; k < 8 && first + k < sto_n; ++k) {
    int i = first + k;
    const StoEnt *s = &sto_ents[i];
    float ry = y + 88 + k * 38, rh = 34;
    int sel = i == sto_sel;
    if (sel) round_card(ox, ry, ow, rh, 12, T.sel_fill, T.acc, 1.0f);
    char nm[96];
    const Game *gg = sto_game(s->name);
    if (gg) draw_thumb(gg, ox + 26, ry + 3, 26, rh - 6, 1.0f); /* jeu : sa jaquette */
    else if (s->dir) draw_cylinder(ox + 26, ry + rh / 2, sel ? T.acc_text : T.text_soft); /* dossier */
    else draw_set_icon(ICO_KIND, ox + 26, ry + rh / 2, T.muted); /* fichier */
    fit_text(sel ? ST_SEMI : ST_REG, FS_BODY, sto_label(s->name), 280, nm, sizeof(nm));
    draw_text(sel ? ST_SEMI : ST_REG, (int)ox + 48, (int)ry + 23, FS_BODY, s->dir ? T.text : T.text_soft, nm);
    if (s->size > 0) { /* barre : part de la memoire (pas du plus gros element : il etait toujours plein) */
      long long cap = -1;
      for (int d = 0; d < 4; ++d)
        if (!strncmp(sto_path, sto_devs[d], strlen(sto_devs[d]))) cap = sto_dev_max[d];
      float f = cap > 0 ? (float)((double)s->size / (double)cap) : (float)s->size / (float)top;
      if (f > 1) f = 1;
      round_rect(ox + 340, ry + 13, 170, 8, 4, with_alpha(T.text, 30));
      round_rect(ox + 340, ry + 13, 170 * f < 8 ? 8 : 170 * f, 8, 4, T.acc);
      if (cap > 0) {
        char pc[16];
        double pr = (double)s->size * 100.0 / (double)cap;
        if (pr >= 10) snprintf(pc, sizeof(pc), "%d %%", (int)(pr + 0.5));
        else if (pr >= 0.1) snprintf(pc, sizeof(pc), "%d,%d %%", (int)pr, (int)(pr * 10) % 10);
        else snprintf(pc, sizeof(pc), "< 0,1 %%");
        draw_text(ST_REG, (int)ox + 520, (int)ry + 23, 15, T.muted, pc);
      }
    }
    sto_size_text(s->size, a, sizeof(a));
    draw_text_right(ST_SEMI, (int)(ox + ow - 14), (int)ry + 23, FS_SMALL, T.text, a);
  }
  if (sto_deleting == 1) {
    draw_text(ST_SEMI, (int)ox, (int)(y + h - 18), FS_BODY, T.text, "Suppression en cours...");
  } else if (sto_confirm && sto_sel < sto_n) {
    char q[160], nm[80];
    fit_text(ST_SEMI, FS_BODY, sto_label(sto_ents[sto_sel].name), 300, nm, sizeof(nm));
    sto_size_text(sto_ents[sto_sel].size, a, sizeof(a));
    if (sto_confirm == 1)
      snprintf(q, sizeof(q), L(!strcmp(sto_path, "ux0:app") ? "Désinstaller « %s » (%s) ?" : "Supprimer « %s » (%s) ?"), nm, a);
    else
      snprintf(q, sizeof(q), "%s", L(!strcmp(sto_path, "ux0:app") ? "Vraiment ? Définitif (les sauvegardes sont gardées)."
                                                                 : "Vraiment ? C'est définitif."));
    float cw = 520, ch = 170, cxx = (SCREEN_W - cw) / 2, cyy = (544 - ch) / 2; /* fenetre de confirmation */
    modal_panel(cxx, cyy, cw, ch, 160);
    if (!draw_ico_file(ICO_DELETE, cxx + cw / 2, cyy + 42, 40.0f, T.acc_text)) draw_set_icon(ICO_DELETE, cxx + cw / 2, cyy + 42, T.acc_text);
    char qc[160];
    fit_text(ST_SEMI, FS_BODY, q, (int)cw - 40, qc, sizeof(qc));
    draw_text_center(ST_SEMI, (int)(cxx + cw / 2), (int)cyy + 100, FS_BODY, sto_confirm == 2 ? C(235, 64, 64, 255) : T.text, qc);
    draw_hints((int)cxx + 24, (int)(cyy + ch - 22), FS_SMALL, T.muted, "X Confirmer;O Annuler");
  } else {
    int dir = sto_sel < sto_n && sto_ents[sto_sel].dir && (sto_level() == 0 || (sto_level() == 1 && !strcmp(sto_rel(sto_path), "roms")));
    int del = sto_done && sto_can_delete(sto_sel);
    draw_hints((int)ox, (int)(y + h - 18), FS_SMALL, T.muted,
               dir && del ? "X Ouvrir;S Supprimer;O Retour" : dir ? "X Ouvrir;O Retour" : del ? "S Supprimer;O Retour" : "O Retour");
  }
}

/* ======================================================================
 *  Supprimer un jeu depuis sa fiche (SELECT > Supprimer ce jeu)
 * ====================================================================== */
/* Ce qui part avec le jeu : un fichier (et ses pistes .cue / .gdi / .m3u), son dossier, ou l'application installee.
 * Retourne 0 si le jeu ne se supprime pas d'ici (bulle d'un jeu PSP / PS1, Area Play, applis du systeme...). */
enum { GD_NONE, GD_FILE, GD_DIR, GD_APP };
static int gd_what(const Game *g, char *path, int n) {
  if (!g || !g->id[0]) return GD_NONE;
  if (g->src_path[0]) {
    SceIoStat st;
    if (sceIoGetstat(g->src_path, &st) < 0) return GD_NONE;
    if (SCE_S_ISDIR(st.st_mode)) { /* EasyRPG : le dossier est le jeu */
      snprintf(path, n, "%s", g->src_path);
      return GD_DIR;
    }
    char dir[160];
    snprintf(dir, sizeof(dir), "%s", g->src_path);
    char *sl = strrchr(dir, '/');
    if (!sl) return GD_NONE;
    *sl = 0;
    if (!strcasecmp(sl + 1, "EBOOT.PBP")) { /* PSP / PS1 en EBOOT : tout son dossier de PSP/GAME */
      if (!strstr(dir, "pspemu/PSP/GAME/") && !strstr(dir, "pspemu/psp/game/")) return GD_NONE;
      snprintf(path, n, "%s", dir);
      return GD_DIR;
    }
    if (g->rom > 0 && rom_ignored(sl + 1)) { /* pas un jeu (sauvegarde d'un emulateur listee avant 1.3) : ce fichier seul */
      snprintf(path, n, "%s", g->src_path);
      return GD_FILE;
    }
    if (g->rom > 0) { /* ROM dans un dossier a elle (sous le dossier du systeme) : le dossier entier */
      char rd[160];
      if (rom_dir_of(g->rom - 1, rd, sizeof(rd), NULL) && strcasecmp(dir, rd)) {
        const char *up = strrchr(dir, '/');
        if (up && (size_t)(up - dir) == strlen(rd) && !strncasecmp(dir, rd, strlen(rd))) {
          snprintf(path, n, "%s", dir);
          return GD_DIR;
        }
      }
    }
    snprintf(path, n, "%s", g->src_path);
    return GD_FILE;
  }
  /* application installee (jeu Vita, homebrew) : pas les bulles des jeux PSP / PS1, ni Area Play, ni le systeme */
  if (strlen(g->id) != 9 || !strncmp(g->id, "NPXS", 4) || !strcmp(g->id, VF_TITLE_ID)) return GD_NONE;
  static const char *keep[] = {"ARPL00001", "ARPL00002", "VITASHELL", "PSPEMUCFW", "MLCL00001"};
  for (int k = 0; k < LEN(keep); ++k)
    if (!strcasecmp(g->id, keep[k])) return GD_NONE;
  char p[96];
  snprintf(p, sizeof(p), "ux0:app/%s/data/boot.bin", g->id);
  if (file_exists(p)) return GD_NONE; /* bulle Adrenaline */
  snprintf(p, sizeof(p), "ux0:app/%s/sce_sys/param.sfo", g->id);
  if (!file_exists(p) || g->kind == KIND_PSP) return GD_NONE;
  snprintf(path, n, "ux0:app/%s", g->id);
  return GD_APP;
}
static int gd_can(const Game *g) {
  char p[200];
  return gd_what(g, p, sizeof(p)) != GD_NONE;
}
/* Place liberee (estimation : le dossier, ou le fichier et ses pistes). */
static long long gd_size(const Game *g) {
  char p[200];
  int w = gd_what(g, p, sizeof(p));
  if (w == GD_DIR || w == GD_APP) return xf_dir_size(p, 8);
  if (w != GD_FILE) return 0;
  long long t = xf_fsize(p);
  static char cf[16][128];
  int nc = xf_companions(p, cf, 16);
  char dir[200];
  snprintf(dir, sizeof(dir), "%s", p);
  char *sl = strrchr(dir, '/');
  if (sl) *sl = 0;
  for (int i = 0; i < nc; ++i) {
    char c[330];
    snprintf(c, sizeof(c), "%s/%s", dir, cf[i]);
    t += xf_fsize(c);
  }
  return t;
}
/* Retire le jeu de la bibliotheque sans tout relire (les jeux suivants remontent d'une case). */
static void gd_forget(Game *g) {
  int i = (int)(g - all_apps);
  if (i < 0 || i >= app_n) return;
  free_app_textures(); /* rechargees a l'affichage */
  memmove(&all_apps[i], &all_apps[i + 1], (size_t)(app_n - i - 1) * sizeof(Game));
  memmove(&cache_recs[i], &cache_recs[i + 1], (size_t)(app_n - i - 1) * sizeof(CacheRec));
  --app_n;
  for (int k = 0; k < app_n; ++k) { /* les pointeurs vers leurs propres textes ont bouge avec eux */
    Game *a = &all_apps[k];
    /* images liberees ci-dessus : a recharger (sinon "deja essaye" et plus aucune jaquette) */
    char cp[140];
    a->cover_tried = a->blur_tried = a->bg_queued = a->cover_failed = 0;
    a->cover_pending = cover_file_for(a, cp, sizeof(cp)) || a->icon_idx >= 0; /* comme au chargement (add_app) */
    a->appear = 0;
    a->name = a->title;
    const char *b = a->rom ? strrchr(a->src_path, '/') : NULL;
    a->detail = a->rom ? (b ? b + 1 : a->src_path) : a->id;
  }
  cache_save();
  build_lists();
}
/* Supprime le jeu de la carte (journal dans suppressions.txt) ; 1 = fait. */
static int gd_delete(Game *g, char *err, int en) {
  char p[200];
  int w = gd_what(g, p, sizeof(p)), ok = 0, code = 0;
  snprintf(sto_del_path, sizeof(sto_del_path), "%s", p);
  sto_del_id[0] = 0;
  if (w == GD_APP) {
    snprintf(sto_del_id, sizeof(sto_del_id), "%s", g->id);
    int r = promoter_load(), st = 1;
    if (r >= 0) r = scePromoterUtilityInit();
    if (r >= 0) {
      r = scePromoterUtilityDeletePkg(g->id);
      for (int k = 0; r >= 0 && k < 600; ++k) { /* 60 s au plus */
        if (scePromoterUtilityGetState(&st) < 0 || st == 0) break;
        sceKernelDelayThread(100 * 1000);
      }
      scePromoterUtilityExit();
    }
    code = r;
    ok = r >= 0 && !file_exists(p);
    if (ok) {
      char q[64];
      snprintf(q, sizeof(q), "ux0:patch/%s", g->id);
      tool_rmtree(q);
      snprintf(q, sizeof(q), "ux0:addcont/%s", g->id);
      tool_rmtree(q);
    }
  } else if (w == GD_DIR) {
    tool_rmtree(p);
    SceIoStat st;
    ok = sceIoGetstat(p, &st) < 0;
  } else if (w == GD_FILE) {
    static char cf[16][128];
    int nc = xf_companions(p, cf, 16);
    char dir[200];
    snprintf(dir, sizeof(dir), "%s", p);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0;
    for (int i = 0; i < nc; ++i) {
      char c[330];
      snprintf(c, sizeof(c), "%s/%s", dir, cf[i]);
      sceIoRemove(c);
    }
    code = sceIoRemove(p);
    ok = !file_exists(p);
  }
  sto_journal(ok, code);
  char l[260];
  snprintf(l, sizeof(l), "suppression du jeu %s (%s) %s %08X", g->id, p, ok ? "ok" : "ECHEC", (unsigned)code);
  log_line(l);
  if (!ok) {
    snprintf(err, en, L(w == GD_APP ? "Désinstallation impossible (%08X)" : "Suppression impossible (%08X)"), (unsigned)code);
    return 0;
  }
  gd_forget(g);
  return 1;
}
