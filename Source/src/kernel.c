enum
{
    VGA_COLUMNS = 80,
    VGA_ROWS = 25,
    VGA_TEXT_COLOR = 0x0F00,
    VGA_BLANK = VGA_TEXT_COLOR | ' ',
    VGA_CYAN = 0x0B00,
    VGA_GREEN = 0x0A00,
    VGA_YELLOW = 0x0E00,
    VGA_RED = 0x0C00,
    VGA_TEAL = 0x0300,
    VGA_GRAY = 0x0700,
    VGA_BLOCK = 0xDB,
    VGA_LOWER_HALF = 0xDC,
    VGA_UPPER_HALF = 0xDF,
    VGA_CURSOR_INDEX_PORT = 0x3D4,
    VGA_CURSOR_DATA_PORT = 0x3D5,
    LOG_CAPACITY = 16,
    M1_MEMORY_SLOTS = 10,
    KEY_BACKSPACE = 0x0E,
    KEY_ENTER = 0x1C,
    KEY_LEFT_SHIFT = 0x2A,
    KEY_RIGHT_SHIFT = 0x36,
    QEMU_POWER_PORT = 0x604,
    QEMU_POWER_OFF = 0x2000
};

static volatile unsigned short *const vga = (volatile unsigned short *)0xB8000;
enum { LINE_CAPACITY = VGA_COLUMNS };
static char command_log[LOG_CAPACITY][LINE_CAPACITY + 1];
static unsigned int log_next;
static unsigned int log_count;

struct console
{
    unsigned int row;
    unsigned int column;
};

static int memlab_active;

enum
{
    ROOT_DIRECTORY = 0,
    ENTRY_CAPACITY = 24,
    NAME_CAPACITY = 20,
    PATH_CAPACITY = 40,
    TEXT_CAPACITY = 256
};

enum entry_kind { ENTRY_FREE, ENTRY_FILE, ENTRY_FOLDER };

struct entry
{
    enum entry_kind kind;
    unsigned int parent;
    char name[NAME_CAPACITY + 1];
    char text[TEXT_CAPACITY + 1];
};

struct entry_name
{
    char text[NAME_CAPACITY + 1];
    int folder;
};

static struct entry entries[ENTRY_CAPACITY + 1];
static unsigned int current_directory;
static unsigned int editing_file;
static char draft[TEXT_CAPACITY + 1];
static unsigned int draft_length;

enum { USER_CAPACITY = 12, USERNAME_CAPACITY = 20, PASSWORD_CAPACITY = 32 };
enum session_role { ROLE_GUEST, ROLE_USER, ROLE_ADMIN, ROLE_ROOT };
enum account_action { ACCOUNT_SIGNUP, ACCOUNT_LOGIN, ACCOUNT_SETUP, ACCOUNT_ROOT, ACCOUNT_DELETE };
enum account_step { STEP_NONE, STEP_USERNAME, STEP_PASSWORD };

struct account
{
    char name[USERNAME_CAPACITY + 1];
    char password[PASSWORD_CAPACITY + 1];
};

static struct account users[USER_CAPACITY];
static char admin_password[PASSWORD_CAPACITY + 1];
static enum session_role active_role;
static const char *session_name = "user";
static enum account_action pending_action;
static enum account_step pending_step;
static char pending_username[USERNAME_CAPACITY + 1];

static const struct
{
    const char *name;
    const char *description;
    enum account_action action;
} account_commands[] =
{
    { "signup",   "Create an account. Run it alone for guided prompts.", ACCOUNT_SIGNUP },
    { "login",    "Sign in. Run it alone for guided prompts.", ACCOUNT_LOGIN },
    { "setup",    "Create the admin account once per boot.", ACCOUNT_SETUP },
    { "root",     "Sign in with the root password.", ACCOUNT_ROOT },
    { "del-user", "Delete a standard user (admin or root only).", ACCOUNT_DELETE }
};

// QEMU's default PS/2 keyboard supplies these translated key codes.
static const char keyboard_chars[] =
{
    [0x02] = '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
    [0x0C] = '-', '=',
    [0x10] = 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p',
    [0x1A] = '[', ']',
    [0x1E] = 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l',
    [0x27] = ';', '\'', '\x60',
    [0x2B] = '\\',
    [0x2C] = 'z', 'x', 'c', 'v', 'b', 'n', 'm',
    [0x33] = ',', '.', '/',
    [0x39] = ' '
};

static const char shifted_chars[] =
{
    [0x02] = '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+',
    [0x1A] = '{', '}',
    [0x27] = ':', '"', '~',
    [0x2B] = '|',
    [0x33] = '<', '>', '?'
};

static char keyboard_character(unsigned char key, unsigned int shift)
{
    if (key >= sizeof(keyboard_chars))
    {
        return '\0';
    }
    char character = keyboard_chars[key];
    if (shift && key < sizeof(shifted_chars) && shifted_chars[key] != '\0')
    {
        return shifted_chars[key];
    }
    if (shift && character >= 'a' && character <= 'z')
    {
        return character - 'a' + 'A';
    }
    return character;
}

extern int keyboard_poll(void);

static void write_port(unsigned short port, unsigned char value)
{
    __asm__ volatile ("outb %0, %w1" : : "a"(value), "Nd"(port));
}

static void place_cursor(const struct console *console)
{
    unsigned int column = console->column < VGA_COLUMNS ? console->column : VGA_COLUMNS - 1;
    unsigned int position = console->row * VGA_COLUMNS + column;
    write_port(VGA_CURSOR_INDEX_PORT, 0x0E);
    write_port(VGA_CURSOR_DATA_PORT, (unsigned char)(position >> 8));
    write_port(VGA_CURSOR_INDEX_PORT, 0x0F);
    write_port(VGA_CURSOR_DATA_PORT, (unsigned char)position);
}

static void scroll_up(void)
{
    for (int i = 0; i < VGA_COLUMNS * (VGA_ROWS - 1); i++)
    {
        vga[i] = vga[i + VGA_COLUMNS];
    }
    for (int i = VGA_COLUMNS * (VGA_ROWS - 1); i < VGA_COLUMNS * VGA_ROWS; i++)
    {
        vga[i] = VGA_BLANK;
    }
}

static void next_line(struct console *console)
{
    if (console->row == VGA_ROWS - 1)
    {
        scroll_up();
    }
    else
    {
        console->row++;
    }
    console->column = 0;
}

static void write_char(struct console *console, unsigned char character, unsigned short color)
{
    if (character == '\n')
    {
        next_line(console);
        return;
    }
    if (console->column == VGA_COLUMNS)
    {
        next_line(console);
    }
    vga[console->row * VGA_COLUMNS + console->column] =
        color | character;
    console->column++;
}

static void write_color(struct console *console, const char *text, unsigned short color)
{
    while (*text != '\0')
    {
        write_char(console, (unsigned char)*text++, color);
    }
}

static void write_text(struct console *console, const char *text)
{
    write_color(console, text, VGA_TEXT_COLOR);
}

static void clear_screen(struct console *console)
{
    for (int i = 0; i < VGA_COLUMNS * VGA_ROWS; i++)
    {
        vga[i] = VGA_BLANK;
    }
    console->row = 0;
    console->column = 0;
}

static unsigned char logo_color(char pixel)
{
    switch (pixel)
    {
        case 'c': return VGA_CYAN >> 8;
        case 't': return VGA_TEAL >> 8;
        case 'w': return VGA_TEXT_COLOR >> 8;
        default:  return 0;
    }
}

static void write_logo_cell(struct console *console, char upper, char lower)
{
    unsigned char top = logo_color(upper);
    unsigned char bottom = logo_color(lower);

    // Half-block glyphs fit two logo pixels in one VGA text cell.
    if (top == bottom || (top >= 8 && bottom >= 8))
    {
        write_char(console, top ? VGA_BLOCK : ' ', top << 8);
    }
    else if (bottom < 8)
    {
        write_char(console, VGA_UPPER_HALF, (top | (bottom << 4)) << 8);
    }
    else
    {
        write_char(console, VGA_LOWER_HALF, (bottom | (top << 4)) << 8);
    }
}

static void show_banner(struct console *console)
{
    // The supplied logo sampled into the VGA palette: cyan, teal, white, and black.
    static const char logo[][51] =
    {
        "......................ccccccc.....................",
        ".....................cccttt.......................",
        "...................cccctt.........................",
        "..................cccctt..........w...............",
        ".................ccccttt.........cwc..............",
        ".................cccctt.........wwwwc.............",
        "................ccccttt..........cwc..............",
        "................ccccttt...........w...............",
        "................ccccttt...........................",
        "................ccccttt...........................",
        "................cccctttt..........................",
        "...........c.....ccccttt..........................",
        "..........ccc....cccctttt........t................",
        "...........c......ccccttttt.....t.................",
        "...................ccccttttttttt..................",
        "....................ccccttttttt...................",
        ".....................ccccccccc....................",
        "......................cccccc......................",
        "..................................................",
        "..................................................",
        "wwwwww...............................ccccc...ccccc",
        "wwwwwww.............................ccccccc.cccccc",
        "ww...ww.ww.ww..wwww..wwww..wwww.ww..cc...cc.ct....",
        "ww....w.wwwww.wwwwww.wwwww.wwwwwwww.cc...cc.ccccc.",
        "ww....w.www...wwwwww..wwww.ww.ww.ww.cc...cc..ccccc",
        "ww...ww.ww....wwwwww.wwwww.ww.ww.ww.cc...cc.....cc",
        "wwwwwww.ww....ww.....w..ww.ww.ww.ww.ccccccc.cccccc",
        "wwwwww..ww.....wwww..wwwww.ww.ww.ww..ccccc..ccccc.",
    };
    static const char rule[] =
        "               --------------------------------------------------\n";
    static const char subtitle[] = "SECURITY-ORIENTED OS  /  32-BIT x86";
    const unsigned int width = sizeof(logo[0]) - 1;

    next_line(console);
    for (unsigned int row = 0; row < sizeof(logo) / sizeof(logo[0]); row += 2)
    {
        console->column = (VGA_COLUMNS - width) / 2;
        for (unsigned int column = 0; column < width; column++)
        {
            write_logo_cell(console, logo[row][column], logo[row + 1][column]);
        }
        next_line(console);
    }
    next_line(console);
    console->column = (VGA_COLUMNS - (sizeof(subtitle) - 1)) / 2;
    write_color(console, subtitle, VGA_GRAY);
    next_line(console);
    write_color(console, rule, VGA_TEAL);
    write_color(console, "               [ OK ] Kernel initialized\n"
                         "               [ OK ] Console initialized\n"
                         "               [ OK ] DreamOS ready\n", VGA_GREEN);
    write_color(console, rule, VGA_TEAL);
}

static void remember_command(const char *line)
{
    unsigned int i = 0;
    while (line[i] != '\0')
    {
        command_log[log_next][i] = line[i];
        i++;
    }
    command_log[log_next][i] = '\0';
    log_next = (log_next + 1) % LOG_CAPACITY;
    if (log_count < LOG_CAPACITY)
    {
        log_count++;
    }
}

static void command_help(struct console *console);
static void command_demo_m1_truncate(struct console *console);
static void command_demo_m1_reject(struct console *console);
static void command_demo_m2_memlab(struct console *console);

static void command_about(struct console *console)
{
    write_text(console, "DreamOS is an educational, security-oriented operating system\n"
                        "for 32-bit x86. It is written in C and assembly and tested in QEMU.\n");
}

static void command_exit(struct console *console)
{
    write_text(console, "Shutting down DreamOS...\n");
    // The default QEMU PC uses this ACPI register for guest power-off.
    __asm__ volatile ("outw %w0, %w1" : : "a"(QEMU_POWER_OFF), "Nd"(QEMU_POWER_PORT) : "memory");
}

static void command_clear(struct console *console)
{
    clear_screen(console);
    show_banner(console);
}

static void command_sysinfo(struct console *console)
{
    unsigned int max_leaf = 0;
    unsigned int vendor_words[3];
    char vendor[13];

    // CPUID leaf zero returns the vendor string in EBX, EDX, ECX order.
    __asm__ volatile ("cpuid" : "+a"(max_leaf), "=b"(vendor_words[0]),
                                "=d"(vendor_words[1]), "=c"(vendor_words[2]));
    for (unsigned int i = 0; i < 12; i++)
    {
        vendor[i] = (char)(vendor_words[i / 4] >> (8 * (i % 4)));
    }
    vendor[12] = '\0';

    write_color(console, "System information\n", VGA_CYAN);
    write_text(console, "  Kernel         DreamOS (freestanding C and assembly)\n"
                        "  Architecture   32-bit x86\n"
                        "  CPU vendor     ");
    write_text(console, vendor);
    write_text(console, "\n"
                        "  Console        VGA text mode (80 x 25)\n"
                        "  Keyboard       PS/2\n"
                        "  Command log    RAM only\n"
                        "  File system    RAM only (24 entries)\n");
}

static void command_show_log(struct console *console)
{
    if (log_count == 0)
    {
        write_text(console, "Command log is empty.\n");
        return;
    }

    write_color(console, "Command log (oldest first)\n", VGA_CYAN);
    unsigned int oldest = (log_next + LOG_CAPACITY - log_count) % LOG_CAPACITY;
    for (unsigned int i = 0; i < log_count; i++)
    {
        write_color(console, "  > ", VGA_GRAY);
        write_text(console, command_log[(oldest + i) % LOG_CAPACITY]);
        next_line(console);
    }
}

static void command_clearlog(struct console *console)
{
    log_count = 0;
    log_next = 0;
    for (unsigned int i = 0; i < LOG_CAPACITY; i++)
    {
        for (unsigned int j = 0; j < sizeof(command_log[i]); j++)
        {
            command_log[i][j] = '\0';
        }
    }
    write_color(console, "Command log cleared.\n", VGA_GREEN);
}

static int text_matches(const char *left, const char *right)
{
    while (*left == *right && *left != '\0')
    {
        left++;
        right++;
    }
    return *left == *right;
}

static void write_path(struct console *console, unsigned int directory, unsigned short color)
{
    if (directory != ROOT_DIRECTORY)
    {
        write_path(console, entries[directory].parent, color);
        write_color(console, "\\", color);
        write_color(console, entries[directory].name, color);
    }
}

static unsigned int path_length(unsigned int directory)
{
    unsigned int length = 0;
    while (directory != ROOT_DIRECTORY)
    {
        length++;
        for (unsigned int i = 0; entries[directory].name[i] != '\0'; i++)
        {
            length++;
        }
        directory = entries[directory].parent;
    }
    return length;
}

static void show_prompt(struct console *console)
{
    if (memlab_active)
    {
        write_color(console, "<memlab> ", VGA_CYAN);
    }
    else if (pending_step == STEP_USERNAME)
    {
        write_text(console, "Username: ");
    }
    else if (pending_step == STEP_PASSWORD)
    {
        write_text(console, "Password: ");
    }
    else if (editing_file != 0)
    {
        write_color(console, "write> ", VGA_GREEN);
    }
    else
    {
        unsigned short color = VGA_CYAN;
        if (active_role == ROLE_ADMIN)
        {
            color = VGA_YELLOW;
        }
        else if (active_role == ROLE_ROOT)
        {
            color = VGA_GREEN;
        }
        write_color(console, "<", color);
        write_color(console, session_name, color);
        write_path(console, current_directory, color);
        write_color(console, "> ", color);
    }
    place_cursor(console);
}

static int is_child(unsigned int index, unsigned int directory)
{
    return entries[index].kind != ENTRY_FREE && entries[index].parent == directory;
}

static unsigned int find_child(const char *name)
{
    for (unsigned int i = 1; i <= ENTRY_CAPACITY; i++)
    {
        if (is_child(i, current_directory) && text_matches(entries[i].name, name))
        {
            return i;
        }
    }
    return 0;
}

static unsigned int find_target(struct console *console, const struct entry_name *name)
{
    unsigned int index = find_child(name->text);
    if (index == 0 || (name->folder && entries[index].kind != ENTRY_FOLDER))
    {
        write_color(console, "No matching entry in this folder.\n", VGA_RED);
        return 0;
    }
    return index;
}

static void command_make(struct console *console, const struct entry_name *name)
{
    if (find_child(name->text) != 0)
    {
        write_color(console, "That name is already in use.\n", VGA_RED);
        return;
    }
    unsigned int length = 0;
    while (name->text[length] != '\0')
    {
        length++;
    }
    if (name->folder && path_length(current_directory) + 1 + length > PATH_CAPACITY)
    {
        write_color(console, "Folder path is too long. Use a shorter name or path.\n", VGA_RED);
        return;
    }
    for (unsigned int i = 1; i <= ENTRY_CAPACITY; i++)
    {
        if (entries[i].kind == ENTRY_FREE)
        {
            entries[i].kind = name->folder ? ENTRY_FOLDER : ENTRY_FILE;
            entries[i].parent = current_directory;
            for (unsigned int j = 0; j <= length; j++)
            {
                entries[i].name[j] = name->text[j];
            }
            entries[i].text[0] = '\0';
            write_color(console, name->folder ? "Folder created.\n" : "Text file created.\n",
                        VGA_GREEN);
            return;
        }
    }
    write_color(console, "File system is full (24 entries).\n", VGA_RED);
}

static void command_open(struct console *console, const struct entry_name *name)
{
    unsigned int index = find_target(console, name);
    if (index == 0)
    {
        return;
    }
    if (entries[index].kind == ENTRY_FOLDER)
    {
        current_directory = index;
    }
    else
    {
        write_color(console, entries[index].name, VGA_CYAN);
        next_line(console);
        write_text(console, entries[index].text[0] ? entries[index].text : "(Empty file)\n");
    }
}

static void command_write(struct console *console, const struct entry_name *name)
{
    unsigned int index = find_target(console, name);
    if (index == 0)
    {
        return;
    }
    if (entries[index].kind == ENTRY_FOLDER)
    {
        write_color(console, "Choose a text file to write to.\n", VGA_RED);
        return;
    }
    editing_file = index;
    draft_length = 0;
    write_text(console, "Enter text, then type EOF on its own line to replace the file and save.\n");
}

static void submit_text(struct console *console, const char *line, unsigned int length)
{
    if (text_matches(line, "EOF") || text_matches(line, "eof"))
    {
        for (unsigned int i = 0; i < draft_length; i++)
        {
            entries[editing_file].text[i] = draft[i];
        }
        entries[editing_file].text[draft_length] = '\0';
        editing_file = 0;
        write_color(console, "Saved in RAM.\n", VGA_GREEN);
        return;
    }
    if (draft_length + length + 1 > TEXT_CAPACITY)
    {
        write_color(console, "Line did not fit. Type EOF to save the text already entered.\n",
                    VGA_RED);
        return;
    }
    for (unsigned int i = 0; i < length; i++)
    {
        draft[draft_length++] = line[i];
    }
    draft[draft_length++] = '\n';
}

static void remove_entry(unsigned int index)
{
    if (entries[index].kind == ENTRY_FOLDER)
    {
        for (unsigned int i = 1; i <= ENTRY_CAPACITY; i++)
        {
            if (is_child(i, index))
            {
                remove_entry(i);
            }
        }
    }
    entries[index].kind = ENTRY_FREE;
}

static void command_delete(struct console *console, const struct entry_name *name)
{
    unsigned int index = find_target(console, name);
    if (index != 0)
    {
        remove_entry(index);
        write_color(console, "Deleted.\n", VGA_GREEN);
    }
}

static void command_back(struct console *console)
{
    if (current_directory == ROOT_DIRECTORY)
    {
        write_text(console, "You are at the root folder.\n");
    }
    else
    {
        current_directory = entries[current_directory].parent;
    }
}

static void command_home(struct console *console)
{
    (void)console;
    current_directory = ROOT_DIRECTORY;
}

static void command_where(struct console *console)
{
    write_text(console, "Current folder: ");
    if (current_directory == ROOT_DIRECTORY)
    {
        write_text(console, "\\");
    }
    else
    {
        write_path(console, current_directory, VGA_CYAN);
    }
    next_line(console);
}

static unsigned int list_entries(struct console *console, unsigned int directory,
                                 unsigned int depth, int recursive)
{
    unsigned int count = 0;
    for (unsigned int i = 1; i <= ENTRY_CAPACITY; i++)
    {
        if (!is_child(i, directory))
        {
            continue;
        }
        count++;
        for (unsigned int level = 0; level < depth; level++)
        {
            write_text(console, "  ");
        }
        write_color(console, "|-- ", VGA_GRAY);
        if (entries[i].kind == ENTRY_FOLDER)
        {
            write_color(console, entries[i].name, VGA_CYAN);
            write_color(console, "/", VGA_CYAN);
            next_line(console);
            if (recursive)
            {
                list_entries(console, i, depth + 1, recursive);
            }
        }
        else
        {
            write_text(console, entries[i].name);
            next_line(console);
        }
    }
    return count;
}

static void command_tree(struct console *console)
{
    write_color(console, "\\\n", VGA_CYAN);
    list_entries(console, ROOT_DIRECTORY, 0, 1);
}

static void command_show(struct console *console)
{
    command_where(console);
    if (list_entries(console, current_directory, 0, 0) == 0)
    {
        write_text(console, "(Empty folder)\n");
    }
}

static void copy_text(char *destination, const char *source)
{
    while (*source != '\0')
    {
        *destination++ = *source++;
    }
    *destination = '\0';
}

static void wipe_text(volatile char *text, unsigned int capacity)
{
    for (unsigned int i = 0; i < capacity; i++)
    {
        text[i] = '\0';
    }
}

static char lowercase(char character)
{
    if (character >= 'A' && character <= 'Z')
    {
        return character - 'A' + 'a';
    }
    return character;
}

static int normalize_username(const char *input, char *name)
{
    unsigned int i = 0;
    while (input[i] != '\0' && i < USERNAME_CAPACITY)
    {
        char character = lowercase(input[i]);
        if (!((character >= 'a' && character <= 'z') ||
              (character >= '0' && character <= '9') ||
              character == '-' || character == '_'))
        {
            return 0;
        }
        name[i++] = character;
    }
    name[i] = '\0';
    return i > 0 && input[i] == '\0';
}

static int valid_password(const char *password)
{
    unsigned int i = 0;
    while (password[i] != '\0' && i < PASSWORD_CAPACITY)
    {
        if (password[i] <= ' ' || password[i] > '~')
        {
            return 0;
        }
        i++;
    }
    return i > 0 && password[i] == '\0';
}

static struct account *find_user(const char *name)
{
    for (unsigned int i = 0; i < USER_CAPACITY; i++)
    {
        if (text_matches(users[i].name, name))
        {
            return &users[i];
        }
    }
    return 0;
}

static void signup_user(struct console *console, const char *name, const char *password)
{
    if (text_matches(name, "admin") || text_matches(name, "dreamos") ||
        text_matches(name, "root") || text_matches(name, "user") || find_user(name))
    {
        write_color(console, "That username is already in use or reserved.\n", VGA_RED);
        return;
    }
    struct account *account = find_user("");
    if (account == 0)
    {
        write_color(console, "User account storage is full.\n", VGA_RED);
        return;
    }
    copy_text(account->name, name);
    copy_text(account->password, password);
    write_color(console, "[ OK ] Account created. Use login to sign in.\n", VGA_GREEN);
}

static void start_session(struct console *console, enum session_role role, const char *name)
{
    active_role = role;
    session_name = name;
    write_color(console, "[ OK ] Authentication successful.\n", VGA_GREEN);
    write_text(console, "Welcome, ");
    write_text(console, name);
    write_text(console, "!\n");
}

static void login_user(struct console *console, const char *name, const char *password)
{
    struct account *account = find_user(name);
    if (text_matches(name, "admin") && text_matches(admin_password, password))
    {
        start_session(console, ROLE_ADMIN, "admin");
    }
    else if (account != 0 && text_matches(account->password, password))
    {
        start_session(console, ROLE_USER, account->name);
    }
    else
    {
        write_color(console, "[ ERROR ] Authentication failed.\n", VGA_RED);
    }
}

static void delete_user(struct console *console, const char *name)
{
    struct account *account = find_user(name);
    if (account == 0)
    {
        write_color(console, "No standard user by that name.\n", VGA_RED);
        return;
    }
    wipe_text(account->name, sizeof(account->name));
    wipe_text(account->password, sizeof(account->password));
    write_color(console, "[ OK ] User deleted.\n", VGA_GREEN);
}

static void finish_account_action(struct console *console, enum account_action action,
                                  const char *name, const char *password)
{
    if (action == ACCOUNT_DELETE)
    {
        delete_user(console, name);
        return;
    }
    if (!valid_password(password))
    {
        write_color(console, "Use a password of 1-32 characters without spaces.\n", VGA_RED);
        return;
    }

    switch (action)
    {
        case ACCOUNT_SIGNUP:
            signup_user(console, name, password);
            break;
        case ACCOUNT_LOGIN:
            login_user(console, name, password);
            break;
        case ACCOUNT_SETUP:
            copy_text(admin_password, password);
            write_color(console, "[ OK ] Admin account created. Sign in as admin.\n", VGA_GREEN);
            break;
        case ACCOUNT_ROOT:
            if (text_matches(password, "haider"))
            {
                start_session(console, ROLE_ROOT, "dreamos");
            }
            else
            {
                write_color(console, "[ ERROR ] Authentication failed.\n", VGA_RED);
            }
            break;
        case ACCOUNT_DELETE:
            break;
    }
}

static void command_logout(struct console *console)
{
    if (active_role == ROLE_GUEST)
    {
        write_text(console, "You are already signed out.\n");
        return;
    }
    active_role = ROLE_GUEST;
    session_name = "user";
    write_color(console, "[ OK ] Signed out.\n", VGA_GREEN);
}

static void command_all_users(struct console *console)
{
    write_color(console, "Accounts\n", VGA_CYAN);
    write_color(console, "  dreamos (root)\n", VGA_GREEN);
    if (admin_password[0] != '\0')
    {
        write_color(console, "  admin (administrator)\n", VGA_YELLOW);
    }
    for (unsigned int i = 0; i < USER_CAPACITY; i++)
    {
        if (users[i].name[0] != '\0')
        {
            write_text(console, "  ");
            write_text(console, users[i].name);
            next_line(console);
        }
    }
}

static const struct
{
    const char *name;
    const char *description;
    void (*run)(struct console *console);
} commands[] =
{
    { "help",     "List available commands.", command_help },
    { "about",    "Show information about DreamOS.", command_about },
    { "sysinfo",  "Show CPU, kernel, and console information.", command_sysinfo },
    { "clear",    "Clear the screen.", command_clear },
    { "log",      "Show recent commands from RAM.", command_show_log },
    { "clearlog", "Erase the command log.", command_clearlog },
    { "back",     "Go up one folder.", command_back },
    { "home",     "Return to the root folder.", command_home },
    { "where",    "Show the current folder path.", command_where },
    { "show",     "List the current folder's contents.", command_show },
    { "tree",     "Show all files and folders from the root.", command_tree },
    { "logout",   "Return to the guest session.", command_logout },
    { "all-users","List user accounts.", command_all_users },
    { "demo-m1-truncate", "Keep the bytes that fit (root only).", command_demo_m1_truncate },
    { "demo-m1-reject",   "Reject input that does not fit (root only).", command_demo_m1_reject },
    { "demo-m2-memlab",   "Enter Memory Lab (root only).", command_demo_m2_memlab },
    { "exit",     "Shut down DreamOS and close QEMU.", command_exit }
};

static const struct
{
    const char *name;
    const char *usage;
    const char *description;
    void (*run)(struct console *console, const struct entry_name *name);
} file_commands[] =
{
    { "make",   "make(name)",   "Create a file. End the name with \\ for a folder.", command_make },
    { "open",   "open(name)",   "Enter a folder or read a text file.", command_open },
    { "write",  "write(name)",  "Replace a file's text. Type EOF to save.", command_write },
    { "delete", "delete(name)", "Delete a file or a folder and its contents.", command_delete }
};

static void show_help_entry(struct console *console, const char *usage, const char *description)
{
    write_color(console, usage, VGA_CYAN);
    write_text(console, " - ");
    write_text(console, description);
    next_line(console);
}

static void command_help(struct console *console)
{
    write_color(console, "Available commands:\n", VGA_CYAN);
    for (unsigned int i = 0; i < sizeof(commands) / sizeof(commands[0]); i++)
    {
        show_help_entry(console, commands[i].name, commands[i].description);
    }
    for (unsigned int i = 0; i < sizeof(file_commands) / sizeof(file_commands[0]); i++)
    {
        show_help_entry(console, file_commands[i].usage, file_commands[i].description);
    }
    for (unsigned int i = 0; i < sizeof(account_commands) / sizeof(account_commands[0]); i++)
    {
        show_help_entry(console, account_commands[i].name, account_commands[i].description);
    }
}

static int valid_name_character(char character)
{
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') ||
           character == ' ' || character == '.' || character == '-' || character == '_';
}

static int parse_entry_name(const char *input, struct entry_name *name)
{
    if (input[0] != '(')
    {
        return 0;
    }
    input++;
    unsigned int length = 0;
    while (valid_name_character(*input) && length < NAME_CAPACITY)
    {
        name->text[length++] = *input++;
    }
    name->folder = *input == '\\';
    input += name->folder;
    name->text[length] = '\0';

    return input[0] == ')' && input[1] == '\0' &&
           length != 0 && name->text[0] != ' ' && name->text[length - 1] != ' ' &&
           !text_matches(name->text, ".") && !text_matches(name->text, "..");
}

static int run_file_command(struct console *console, const char *line)
{
    for (unsigned int i = 0; i < sizeof(file_commands) / sizeof(file_commands[0]); i++)
    {
        const char *name = file_commands[i].name;
        const char *input = line;
        while (*name != '\0' && *name == *input)
        {
            name++;
            input++;
        }
        if (*name != '\0' || (*input != '(' && *input != '\0'))
        {
            continue;
        }

        struct entry_name target;
        if (parse_entry_name(input, &target))
        {
            file_commands[i].run(console, &target);
        }
        else
        {
            write_color(console, "Use ", VGA_RED);
            write_color(console, file_commands[i].usage, VGA_RED);
            write_color(console, " with a name of 1-20 characters.\n", VGA_RED);
        }
        return 1;
    }
    return 0;
}

static int find_account_command(const char *line, const char **arguments)
{
    while (*line == ' ')
    {
        line++;
    }
    for (unsigned int i = 0; i < sizeof(account_commands) / sizeof(account_commands[0]); i++)
    {
        const char *name = account_commands[i].name;
        const char *input = line;
        while (*name != '\0' && *name == lowercase(*input))
        {
            name++;
            input++;
        }
        if (*name != '\0' || (*input != '\0' && *input != ' ' &&
                              *input != '(' && *input != '"'))
        {
            continue;
        }
        while (*input == ' ')
        {
            input++;
        }
        *arguments = input;
        return i;
    }
    return -1;
}

static int action_has_username(enum account_action action)
{
    return action == ACCOUNT_LOGIN || action == ACCOUNT_SIGNUP || action == ACCOUNT_DELETE;
}

static int read_account_word(const char **input, char *word, unsigned int capacity)
{
    const char *start = *input;
    int quoted = *start == '"';
    start += quoted;
    const char *end = start;
    while (*end != '\0' && *end != (quoted ? '"' : ' '))
    {
        end++;
    }
    unsigned int length = end - start;
    if (length == 0 || length >= capacity || (quoted && *end != '"'))
    {
        return 0;
    }
    end += quoted;
    if (*end != ' ' && *end != '\0')
    {
        return 0;
    }
    while (*end == ' ')
    {
        end++;
    }
    for (unsigned int i = 0; i < length; i++)
    {
        word[i] = start[i];
    }
    word[length] = '\0';
    *input = end;
    return 1;
}

static void username_error(struct console *console)
{
    write_color(console, "Use 1-20 letters, digits, underscores, or hyphens for usernames.\n",
                VGA_RED);
}

static void run_account_command(struct console *console, enum account_action action,
                                const char *arguments)
{
    if (action == ACCOUNT_DELETE && active_role != ROLE_ADMIN && active_role != ROLE_ROOT)
    {
        write_color(console, "[ ERROR ] Only admin or root can delete users.\n", VGA_RED);
        return;
    }
    if (action == ACCOUNT_SETUP && admin_password[0] != '\0')
    {
        write_color(console, "[ ERROR ] Admin setup has already been completed.\n", VGA_RED);
        return;
    }
    if (*arguments == '\0')
    {
        pending_action = action;
        pending_step = action_has_username(action) ? STEP_USERNAME : STEP_PASSWORD;
        return;
    }
    if (*arguments == '(')
    {
        write_color(console, "Use spaces between account arguments, or run without arguments.\n",
                    VGA_RED);
        return;
    }

    char name[USERNAME_CAPACITY + 1] = "";
    if (action_has_username(action))
    {
        char username[USERNAME_CAPACITY + 1];
        if (!read_account_word(&arguments, username, sizeof(username)) ||
            !normalize_username(username, name))
        {
            username_error(console);
            return;
        }
    }
    char password[PASSWORD_CAPACITY + 1] = "";
    if ((action == ACCOUNT_DELETE || read_account_word(&arguments, password, sizeof(password))) &&
        *arguments == '\0')
    {
        finish_account_action(console, action, name, password);
    }
    else
    {
        write_color(console, "Invalid arguments. Run the command alone for guided prompts.\n",
                    VGA_RED);
    }
    wipe_text(password, sizeof(password));
}

static void submit_account_input(struct console *console, const char *line)
{
    if (pending_step == STEP_USERNAME)
    {
        if (!normalize_username(line, pending_username))
        {
            username_error(console);
            pending_step = STEP_NONE;
        }
        else if (pending_action == ACCOUNT_DELETE)
        {
            finish_account_action(console, pending_action, pending_username, "");
            pending_step = STEP_NONE;
        }
        else
        {
            pending_step = STEP_PASSWORD;
        }
    }
    else
    {
        next_line(console);
        finish_account_action(console, pending_action, pending_username, line);
        pending_step = STEP_NONE;
    }
}

static unsigned int hidden_input_start(const char *line, unsigned int length)
{
    if (pending_step == STEP_PASSWORD)
    {
        return 0;
    }
    if (pending_step != STEP_NONE || editing_file != 0)
    {
        return length;
    }

    const char *arguments;
    int command = find_account_command(line, &arguments);
    if (command < 0 || account_commands[command].action == ACCOUNT_DELETE)
    {
        return length;
    }
    if (*arguments != '(' && action_has_username(account_commands[command].action))
    {
        while (*arguments != ' ' && *arguments != '\0')
        {
            arguments++;
        }
        while (*arguments == ' ')
        {
            arguments++;
        }
    }
    return arguments - line;
}

static void redraw_input(struct console *console, unsigned int start, const char *line,
                         unsigned int length, unsigned int hidden)
{
    unsigned int width = VGA_COLUMNS - start;
    unsigned int first = length >= width ? length - width + 1 : 0;
    for (unsigned int i = 0; i < width; i++)
    {
        unsigned int index = first + i;
        unsigned char character = ' ';
        if (index < length)
        {
            character = index >= hidden ? '*' : (unsigned char)line[index];
        }
        vga[console->row * VGA_COLUMNS + start + i] = VGA_TEXT_COLOR | character;
    }
    console->column = start + length - first;
    place_cursor(console);
}

static int run_command(struct console *console, char *line, unsigned int length)
{
    while (length > 0 && line[length - 1] == ' ')
    {
        length--;
    }
    line[length] = '\0';
    while (*line == ' ')
    {
        line++;
    }
    if (*line == '\0')
    {
        return 0;
    }

    const char *arguments;
    int account_command = find_account_command(line, &arguments);
    if (account_command >= 0)
    {
        // Keep account actions in the audit trail without storing their inputs.
        remember_command(account_commands[account_command].name);
        run_account_command(console, account_commands[account_command].action, arguments);
        return 1;
    }

    for (unsigned int i = 0; i < sizeof(commands) / sizeof(commands[0]); i++)
    {
        if (text_matches(line, commands[i].name))
        {
            commands[i].run(console);
            if (commands[i].run != command_clearlog)
            {
                remember_command(line);
            }
            return 1;
        }
    }
    remember_command(line);
    if (!run_file_command(console, line))
    {
        write_color(console, "Unknown command. Type help to see available commands.\n", VGA_RED);
    }
    return 1;
}

static unsigned int read_line(struct console *console, char *line, int demo_input)
{
    static unsigned int remaining_key_bytes;
    static unsigned int shift;
    unsigned int length = 0;
    unsigned int input_start = console->column;
    line[0] = '\0';
    place_cursor(console);
    while (1)
    {
        int scan_code = keyboard_poll();
        if (scan_code < 0)
        {
            continue;
        }
        unsigned char key = (unsigned char)scan_code;

        // Skip special keys that send multiple bytes (such as arrows and Pause).
        if (remaining_key_bytes > 0)
        {
            remaining_key_bytes--;
            continue;
        }
        if (key == 0xE0 || key == 0xE1)
        {
            remaining_key_bytes = (key == 0xE0) ? 1 : 5;
            continue;
        }

        unsigned char pressed_key = key & 0x7F;
        if (pressed_key == KEY_LEFT_SHIFT || pressed_key == KEY_RIGHT_SHIFT)
        {
            unsigned int flag = pressed_key == KEY_LEFT_SHIFT ? 1 : 2;
            if (key & 0x80)
            {
                shift &= ~flag;
            }
            else
            {
                shift |= flag;
            }
            continue;
        }

        if (key == KEY_BACKSPACE)
        {
            if (length > 0)
            {
                length--;
                if (length < LINE_CAPACITY)
                {
                    line[length] = '\0';
                    unsigned int hidden = demo_input ? length : hidden_input_start(line, length);
                    redraw_input(console, input_start, line, length, hidden);
                }
            }
        }
        else if (key == KEY_ENTER)
        {
            next_line(console);
            return length;
        }
        else
        {
            char character = keyboard_character(key, shift);
            if (character != '\0' && length < LINE_CAPACITY)
            {
                line[length++] = character;
                line[length] = '\0';
                unsigned int hidden = demo_input ? length : hidden_input_start(line, length);
                redraw_input(console, input_start, line, length, hidden);
            }
            else if (character != '\0' && demo_input && length < ~0u)
            {
                // Count the whole demo line, even after its preview buffer fills.
                length++;
            }
        }
    }
}

static void write_decimal(struct console *console, unsigned int value)
{
    char digits[11];
    unsigned int position = sizeof(digits) - 1;
    digits[position] = '\0';
    do
    {
        digits[--position] = '0' + value % 10;
        value /= 10;
    } while (value != 0);
    write_text(console, digits + position);
}

static void write_hex(struct console *console, unsigned int value, unsigned int digits)
{
    static const char hex_digits[] = "0123456789ABCDEF";
    while (digits > 0)
    {
        digits--;
        unsigned int digit = (value >> (digits * 4)) & 0x0F;
        write_char(console, hex_digits[digit], VGA_TEXT_COLOR);
    }
}

static void write_m1_slot(struct console *console, unsigned char value)
{
    unsigned char label = '.';
    if (value == 0)
    {
        label = '0';
    }
    else if (value >= ' ' && value <= '~')
    {
        label = value;
    }
    write_text(console, "[");
    write_char(console, label, VGA_TEXT_COLOR);
    write_text(console, "]");
}

static void write_m1_layout(struct console *console, const volatile unsigned char *buffer,
                            unsigned int capacity)
{
    write_color(console, "\nMEMORY LAYOUT\n", VGA_CYAN);
    write_text(console, "Base address: 0x");
    write_hex(console, (unsigned long)buffer, 8);
    next_line(console);

    write_text(console, "Offset: ");
    for (unsigned int i = 0; i < M1_MEMORY_SLOTS; i++)
    {
        write_text(console, "+");
        write_hex(console, i, 2);
        write_text(console, "  ");
    }
    write_text(console, "\nData:   ");
    for (unsigned int i = 0; i < M1_MEMORY_SLOTS; i++)
    {
        if (i < capacity)
        {
            write_m1_slot(console, buffer[i]);
            write_text(console, "  ");
        }
        else
        {
            write_color(console, "[--] ", VGA_GRAY);
        }
    }
    write_color(console, "\n\nBYTE DETAILS\n", VGA_CYAN);

    for (unsigned int i = 0; i < capacity; i++)
    {
        unsigned char value = buffer[i];
        write_text(console, "+");
        write_hex(console, i, 2);
        write_text(console, "    0x");
        write_hex(console, (unsigned long)&buffer[i], 8);
        write_text(console, "    ");
        write_m1_slot(console, value);
        write_text(console, "    0x");
        write_hex(console, value, 2);
        next_line(console);
    }
}

static void write_m1_bytes(struct console *console, unsigned int value)
{
    write_decimal(console, value);
    write_text(console, " bytes");
}

static void write_m1_second_column(struct console *console, const char *label)
{
    while (console->column < 32)
    {
        write_char(console, ' ', VGA_TEXT_COLOR);
    }
    write_text(console, label);
}

static void write_m1_summary(struct console *console, unsigned int capacity,
                             unsigned int length, unsigned int stored)
{
    write_text(console, "\nBuffer size: ");
    write_m1_bytes(console, capacity);
    write_m1_second_column(console, "Input size: ");
    write_m1_bytes(console, length);
    write_text(console, "\nStored:      ");
    write_decimal(console, stored);
    write_text(console, "/");
    write_m1_bytes(console, length);
    write_m1_second_column(console, "Discarded:  ");
    write_m1_bytes(console, length - stored);
    next_line(console);
}

static void run_m1_demo(struct console *console, int reject_long_input)
{
    if (active_role != ROLE_ROOT)
    {
        write_color(console, "[ERROR] M1 demos require root mode.\n", VGA_RED);
        return;
    }

    char input[LINE_CAPACITY + 1];
    write_text(console, "Create buffer of size in bytes (1-10): ");
    unsigned int length = read_line(console, input, 1);
    unsigned int capacity = 0;
    if (length == 1 && input[0] >= '1' && input[0] <= '9')
    {
        capacity = input[0] - '0';
    }
    else if (length == 2 && text_matches(input, "10"))
    {
        capacity = M1_MEMORY_SLOTS;
    }
    else
    {
        write_color(console, "[ERROR] Enter a buffer size from 1 to 10.\n", VGA_RED);
        return;
    }

    // This stack buffer is exactly the selected size. There is no extra byte for a terminator.
    volatile unsigned char buffer[capacity];
    for (unsigned int i = 0; i < capacity; i++)
    {
        buffer[i] = 0;
    }

    write_text(console, "Enter input: ");
    length = read_line(console, input, 1);
    unsigned int stored = length;
    if (length > capacity)
    {
        stored = reject_long_input ? 0 : capacity;
    }
    for (unsigned int i = 0; i < stored; i++)
    {
        buffer[i] = (unsigned char)input[i];
    }

    next_line(console);
    if (length > capacity)
    {
        write_color(console, "[WARNING] Input exceeds buffer capacity.\n", VGA_YELLOW);
        if (reject_long_input)
        {
            write_color(console, "[REJECTED] Entire input discarded.\n", VGA_RED);
            write_color(console, "[OK] No data written to buffer after initialization.\n", VGA_GREEN);
        }
        else
        {
            write_color(console, "[OK] Only the first bytes that fit were stored.\n", VGA_GREEN);
        }
    }
    else
    {
        write_color(console, "[OK] All input fits in the buffer.\n", VGA_GREEN);
    }

    write_m1_summary(console, capacity, length, stored);
    write_m1_layout(console, buffer, capacity);
}

static void command_demo_m1_truncate(struct console *console)
{
    run_m1_demo(console, 0);
}

static void command_demo_m1_reject(struct console *console)
{
    run_m1_demo(console, 1);
}

enum
{
    LAB_HEAP_BYTES = 1024,
    LAB_BLOCK_LIMIT = 24,
    LAB_MAX_BLOCK_SIZE = 64,
    LAB_POISON = 0xDD
};

enum lab_state { LAB_ALLOCATED, LAB_FREE };
enum lab_result { LAB_OK, LAB_UNKNOWN_BLOCK, LAB_RELEASED, LAB_TOO_LONG };

struct lab_block
{
    unsigned int id;
    unsigned int offset;
    unsigned int size;
    unsigned int length;
    enum lab_state state;
};

struct lab_heap
{
    volatile unsigned char bytes[LAB_HEAP_BYTES];
    struct lab_block blocks[LAB_BLOCK_LIMIT];
    unsigned int used;
    unsigned int count;
};

// Released ranges stay reserved until the lab closes, preserving their IDs and addresses.
static struct lab_heap user_lab_heap;

static struct lab_block *lab_allocate(struct lab_heap *heap, unsigned int size,
                                      unsigned int id_base)
{
    if (size == 0 || size > LAB_MAX_BLOCK_SIZE || heap->count == LAB_BLOCK_LIMIT ||
        size > LAB_HEAP_BYTES - heap->used)
    {
        return 0;
    }

    struct lab_block *block = &heap->blocks[heap->count];
    block->id = id_base + heap->count + 1;
    block->offset = heap->used;
    block->size = size;
    block->length = 0;
    block->state = LAB_ALLOCATED;
    for (unsigned int i = 0; i < size; i++)
    {
        heap->bytes[block->offset + i] = 0;
    }
    heap->count++;
    heap->used += size;
    return block;
}

static unsigned int lab_address(const struct lab_heap *heap, const struct lab_block *block)
{
    return (unsigned long)&heap->bytes[block->offset];
}

static struct lab_block *lab_find(struct lab_heap *heap, unsigned int value, int by_address)
{
    for (unsigned int i = 0; i < heap->count; i++)
    {
        struct lab_block *block = &heap->blocks[i];
        if (value == (by_address ? lab_address(heap, block) : block->id))
        {
            return block;
        }
    }
    return 0;
}

static enum lab_result lab_block_status(const struct lab_block *block)
{
    if (block == 0)
    {
        return LAB_UNKNOWN_BLOCK;
    }
    return block->state == LAB_ALLOCATED ? LAB_OK : LAB_RELEASED;
}

static enum lab_result lab_write(struct lab_heap *heap, struct lab_block *block, const char *text)
{
    enum lab_result result = lab_block_status(block);
    if (result != LAB_OK)
    {
        return result;
    }
    unsigned int length = 0;
    while (text[length] != '\0')
    {
        length++;
    }
    if (length > block->size)
    {
        return LAB_TOO_LONG;
    }

    for (unsigned int i = 0; i < block->size; i++)
    {
        heap->bytes[block->offset + i] = i < length ? (unsigned char)text[i] : 0;
    }
    block->length = length;
    return LAB_OK;
}

static enum lab_result lab_read(const struct lab_heap *heap, const struct lab_block *block,
                               char *text)
{
    enum lab_result result = lab_block_status(block);
    if (result != LAB_OK)
    {
        return result;
    }
    for (unsigned int i = 0; i < block->length; i++)
    {
        text[i] = (char)heap->bytes[block->offset + i];
    }
    text[block->length] = '\0';
    return LAB_OK;
}

static enum lab_result lab_free(struct lab_heap *heap, struct lab_block *block)
{
    enum lab_result result = lab_block_status(block);
    if (result != LAB_OK)
    {
        return result;
    }
    for (unsigned int i = 0; i < block->size; i++)
    {
        heap->bytes[block->offset + i] = LAB_POISON;
    }
    block->length = 0;
    block->state = LAB_FREE;
    return LAB_OK;
}

static void write_lab_id(struct console *console, unsigned int id)
{
    write_text(console, id < 10 ? "B00" : id < 100 ? "B0" : "B");
    write_decimal(console, id);
}

static void write_lab_address(struct console *console, unsigned int address)
{
    write_text(console, "0x");
    write_hex(console, address, 8);
}

static void write_lab_block(struct console *console, const struct lab_heap *heap,
                            const struct lab_block *block)
{
    write_text(console, "Block ID: ");
    write_lab_id(console, block->id);
    write_text(console, "\nAddress: ");
    write_lab_address(console, lab_address(heap, block));
    write_text(console, "\nSize: ");
    write_m1_bytes(console, block->size);
    write_text(console, block->state == LAB_ALLOCATED ? "\nState: ALLOCATED\n" : "\nState: FREE\n");
}

static int parse_lab_number(const char *text, unsigned int base, unsigned int *value)
{
    unsigned int number = 0;
    if (*text == '\0')
    {
        return 0;
    }
    while (*text != '\0')
    {
        char character = lowercase(*text++);
        unsigned int digit;
        if (character >= '0' && character <= '9')
        {
            digit = character - '0';
        }
        else if (character >= 'a' && character <= 'f')
        {
            digit = character - 'a' + 10;
        }
        else
        {
            return 0;
        }
        if (digit >= base || number > (~0u - digit) / base)
        {
            return 0;
        }
        number = number * base + digit;
    }
    *value = number;
    return 1;
}

static struct lab_block *lab_find_argument(struct lab_heap *heap, const char *argument,
                                          int allow_address)
{
    unsigned int value;
    if (lowercase(argument[0]) == 'b' && parse_lab_number(argument + 1, 10, &value))
    {
        return lab_find(heap, value, 0);
    }
    if (allow_address && argument[0] == '0' && lowercase(argument[1]) == 'x' &&
        parse_lab_number(argument + 2, 16, &value))
    {
        return lab_find(heap, value, 1);
    }
    return 0;
}

static int show_lab_access_rejection(struct console *console, const struct lab_block *block,
                                     enum lab_result result, const char *operation)
{
    if (result == LAB_RELEASED)
    {
        write_color(console, "[REJECTED] USE-AFTER-FREE DETECTED!\n", VGA_RED);
        write_text(console, "Block ");
        write_lab_id(console, block->id);
        write_text(console, " is no longer allocated.\n");
        write_text(console, operation);
        write_text(console, " operation prevented.\n");
    }
    else if (result == LAB_UNKNOWN_BLOCK)
    {
        write_color(console, "[REJECTED] Unknown block ID.\n", VGA_RED);
    }
    else if (result == LAB_TOO_LONG)
    {
        write_color(console, "[REJECTED] Text exceeds the block size. No bytes written.\n", VGA_RED);
    }
    return result != LAB_OK;
}

static void lab_command_alloc(struct console *console, const char *argument)
{
    unsigned int size;
    if (!parse_lab_number(argument, 10, &size) || size == 0 || size > LAB_MAX_BLOCK_SIZE)
    {
        write_color(console, "Use alloc <size> with a size from 1 to 64 bytes.\n", VGA_RED);
        return;
    }
    struct lab_block *block = lab_allocate(&user_lab_heap, size, 0);
    if (block == 0)
    {
        write_color(console, "[REJECTED] Lab heap is full. Exit and re-enter to reset it.\n", VGA_RED);
        return;
    }
    write_color(console, "[OK] Memory allocated.\n\n", VGA_GREEN);
    write_lab_block(console, &user_lab_heap, block);
}

static void lab_command_write(struct console *console, const char *arguments)
{
    char id[LINE_CAPACITY + 1];
    unsigned int length = 0;
    while (arguments[length] != '\0' && arguments[length] != ' ')
    {
        id[length] = arguments[length];
        length++;
    }
    if (arguments[length] == '\0')
    {
        write_color(console, "Use write <ID> <text>.\n", VGA_RED);
        return;
    }
    id[length] = '\0';
    const char *text = arguments + length + 1;
    struct lab_block *block = lab_find_argument(&user_lab_heap, id, 0);
    enum lab_result result = lab_write(&user_lab_heap, block, text);
    if (show_lab_access_rejection(console, block, result, "Write"))
    {
        return;
    }
    write_color(console, "[OK] ", VGA_GREEN);
    write_decimal(console, block->length);
    write_text(console, " bytes written to ");
    write_lab_id(console, block->id);
    write_text(console, ".\n");
}

static void lab_command_read(struct console *console, const char *argument)
{
    char text[LAB_MAX_BLOCK_SIZE + 1];
    struct lab_block *block = lab_find_argument(&user_lab_heap, argument, 0);
    enum lab_result result = lab_read(&user_lab_heap, block, text);
    if (show_lab_access_rejection(console, block, result, "Read"))
    {
        return;
    }
    write_text(console, "Block: ");
    write_lab_id(console, block->id);
    write_text(console, "\nContents: ");
    write_text(console, block->length ? text : "(empty)");
    write_text(console, "\nSize: ");
    write_decimal(console, block->length);
    write_text(console, " / ");
    write_m1_bytes(console, block->size);
    next_line(console);
}

static void lab_command_inspect(struct console *console, const char *argument)
{
    struct lab_block *block = lab_find_argument(&user_lab_heap, argument, 0);
    enum lab_result result = lab_block_status(block);
    if (result == LAB_UNKNOWN_BLOCK)
    {
        write_color(console, "[REJECTED] Unknown block ID.\n", VGA_RED);
        return;
    }

    write_color(console, "========== BLOCK INSPECTION ==========\n\n", VGA_CYAN);
    write_lab_block(console, &user_lab_heap, block);
    if (result == LAB_RELEASED)
    {
        write_text(console, "\nReleased memory is poisoned with 0xDD. Only metadata is shown.\n");
    }
    else
    {
        write_text(console, "\nMemory contents:\n");
        for (unsigned int i = 0; i < block->size; i++)
        {
            write_text(console, "[");
            write_hex(console, user_lab_heap.bytes[block->offset + i], 2);
            write_text(console, "]");
            if ((i + 1) % 8 == 0 || i + 1 == block->size)
            {
                next_line(console);
            }
        }
    }
    write_color(console, "\n======================================\n", VGA_CYAN);
}

static void lab_command_free(struct console *console, const char *argument)
{
    struct lab_block *block = lab_find_argument(&user_lab_heap, argument, 1);
    enum lab_result result = lab_free(&user_lab_heap, block);
    if (result == LAB_OK)
    {
        write_color(console, "[OK] Block ", VGA_GREEN);
        write_lab_id(console, block->id);
        write_text(console, " released.\n");
        write_color(console, "[OK] Memory poisoned with 0xDD.\n", VGA_GREEN);
        write_text(console, "State: FREE\n");
        return;
    }
    if (result == LAB_RELEASED)
    {
        write_color(console, "[REJECTED] DOUBLE FREE DETECTED!\n", VGA_RED);
        write_text(console, "Block ");
        write_lab_id(console, block->id);
        write_text(console, " has already been released.\n");
    }
    else
    {
        write_color(console, "[REJECTED] INVALID FREE!\n", VGA_RED);
        write_text(console, "ID or address does not belong to a known block.\n");
    }
    write_text(console, "No memory modification performed.\n");
}

static int lab_verify_poison(const struct lab_heap *heap, const struct lab_block *block)
{
    if (block->state != LAB_FREE || block->length != 0)
    {
        return 0;
    }
    // This diagnostic checks the heap's reserved backing array, never a stale client pointer.
    for (unsigned int i = 0; i < block->size; i++)
    {
        if (heap->bytes[block->offset + i] != LAB_POISON)
        {
            return 0;
        }
    }
    return 1;
}

static void lab_test_step(struct console *console, int success, const char *passed,
                          const char *failed)
{
    write_color(console, success ? passed : failed, success ? VGA_GRAY : VGA_RED);
}

static struct lab_block *lab_test_allocate(struct console *console, struct lab_heap *heap)
{
    struct lab_block *block = lab_allocate(heap, 16, 100);
    if (block == 0)
    {
        write_color(console, "1. Allocation failed. Remaining steps skipped.\n", VGA_RED);
        return 0;
    }
    write_text(console, "1. Allocated ");
    write_lab_id(console, block->id);
    write_text(console, " (16 bytes) at ");
    write_lab_address(console, lab_address(heap, block));
    next_line(console);
    return block;
}

static int lab_test_write_and_release(struct console *console, struct lab_heap *heap,
                                      struct lab_block *block)
{
    char text[LAB_MAX_BLOCK_SIZE + 1];
    int written = lab_write(heap, block, "Test data") == LAB_OK &&
                  lab_read(heap, block, text) == LAB_OK && text_matches(text, "Test data");
    lab_test_step(console, written, "2. Wrote and verified test data.\n",
                  "2. Writing or verifying test data failed.\n");
    int released = lab_free(heap, block) == LAB_OK && lab_verify_poison(heap, block);
    lab_test_step(console, released, "3. Released the block and verified 0xDD poisoning.\n",
                  "3. Release or 0xDD poisoning check failed.\n");
    return written && released;
}

static int lab_test_double_free(struct console *console, struct lab_heap *heap)
{
    struct lab_block *block = lab_test_allocate(console, heap);
    if (block == 0)
    {
        return 0;
    }
    int prepared = lab_test_write_and_release(console, heap, block);
    int rejected = lab_free(heap, lab_find(heap, block->id, 0)) == LAB_RELEASED &&
                   lab_verify_poison(heap, block);
    lab_test_step(console, rejected, "4. Repeated free rejected. Block remains FREE and poisoned.\n",
                  "4. Repeated free returned the wrong result or changed the block.\n");
    return prepared && rejected;
}

static int lab_test_invalid_free(struct console *console, struct lab_heap *heap)
{
    const unsigned int invalid_address = 0xDEADBEEF;
    struct lab_block *live = lab_allocate(heap, 16, 100);
    if (live == 0 || lab_write(heap, live, "Keep") != LAB_OK)
    {
        write_color(console, "1. Could not prepare a live control block.\n", VGA_RED);
        return 0;
    }
    unsigned int interior = lab_address(heap, live) + 1;
    write_text(console, "1. Trying ");
    write_lab_address(console, invalid_address);
    write_text(console, " and interior address ");
    write_lab_address(console, interior);
    next_line(console);
    write_text(console, "2. Checking both addresses against allocator records.\n");

    enum lab_result outside = lab_free(heap, lab_find(heap, invalid_address, 1));
    enum lab_result inside = lab_free(heap, lab_find(heap, interior, 1));
    char text[LAB_MAX_BLOCK_SIZE + 1];
    int rejected = outside == LAB_UNKNOWN_BLOCK && inside == LAB_UNKNOWN_BLOCK &&
                   lab_read(heap, live, text) == LAB_OK && text_matches(text, "Keep");
    lab_test_step(console, rejected, "3. Both rejected. The live block is unchanged.\n",
                  "3. An invalid address was accepted or the live block changed.\n");
    return rejected;
}

static int lab_test_use_after_free(struct console *console, struct lab_heap *heap)
{
    struct lab_block *block = lab_test_allocate(console, heap);
    if (block == 0)
    {
        return 0;
    }
    int prepared = lab_test_write_and_release(console, heap, block);
    char text[LAB_MAX_BLOCK_SIZE + 1] = "Unchanged";
    struct lab_block *released = lab_find(heap, block->id, 0);
    int read_rejected = lab_read(heap, released, text) == LAB_RELEASED &&
                        text_matches(text, "Unchanged");
    int write_rejected = lab_write(heap, released, "New data") == LAB_RELEASED &&
                         lab_verify_poison(heap, block);
    lab_test_step(console, read_rejected, "4. READ rejected. Output is unchanged.\n",
                  "4. READ returned the wrong result or changed its output.\n");
    lab_test_step(console, write_rejected, "5. WRITE rejected. Poison bytes are unchanged.\n",
                  "5. WRITE returned the wrong result or changed the block.\n");
    return prepared && read_rejected && write_rejected;
}

static unsigned int lab_test_result(struct console *console, int success, const char *name)
{
    write_color(console, success ? "[PASS] " : "[FAIL] ", success ? VGA_GREEN : VGA_RED);
    write_text(console, name);
    next_line(console);
    return success;
}

static void lab_command_autotest(struct console *console, const char *argument)
{
    if (*argument != '\0')
    {
        write_color(console, "Use autotest without arguments.\n", VGA_RED);
        return;
    }

    struct lab_heap test_heap;
    test_heap.used = 0;
    test_heap.count = 0;
    write_color(console, "========== MEMORY SECURITY TEST ==========\n", VGA_CYAN);
    write_color(console, "[TEST 01] DOUBLE FREE\n", VGA_CYAN);
    unsigned int passed = lab_test_result(console, lab_test_double_free(console, &test_heap),
                                          "Double Free Protection");
    write_color(console, "\n[TEST 02] INVALID FREE\n", VGA_CYAN);
    passed += lab_test_result(console, lab_test_invalid_free(console, &test_heap),
                              "Invalid Free Protection");
    write_color(console, "\n[TEST 03] USE-AFTER-FREE\n", VGA_CYAN);
    passed += lab_test_result(console, lab_test_use_after_free(console, &test_heap),
                              "Use-After-Free Protection");

    write_text(console, "Tests Passed: ");
    write_decimal(console, passed);
    write_text(console, " / 3      Tests Failed: ");
    write_decimal(console, 3 - passed);
    next_line(console);
    lab_test_step(console, passed == 3, "M2 MEMORY PROTECTION: VERIFIED\n",
                  "M2 MEMORY PROTECTION: TEST FAILURES\n");
}

static void lab_command_exit(struct console *console, const char *argument)
{
    if (*argument != '\0')
    {
        write_color(console, "Use exit without arguments.\n", VGA_RED);
        return;
    }
    for (unsigned int i = 0; i < user_lab_heap.used; i++)
    {
        user_lab_heap.bytes[i] = 0;
    }
    user_lab_heap.used = 0;
    user_lab_heap.count = 0;
    memlab_active = 0;
    write_text(console, "Left Memory Lab.\n");
}

static const struct
{
    const char *name;
    const char *description;
    void (*run)(struct console *console, const char *argument);
} lab_commands[] =
{
    { "alloc",    "Allocate memory", lab_command_alloc },
    { "write",    "Write to memory", lab_command_write },
    { "read",     "Read memory", lab_command_read },
    { "inspect",  "Inspect a block", lab_command_inspect },
    { "free",     "Release memory", lab_command_free },
    { "autotest", "Run security tests", lab_command_autotest },
    { "exit",     "Leave Memory Lab", lab_command_exit }
};

static void command_demo_m2_memlab(struct console *console)
{
    if (active_role != ROLE_ROOT)
    {
        write_color(console, "[ERROR] Memory Lab requires root mode.\n", VGA_RED);
        return;
    }
    memlab_active = 1;
    write_color(console, "========================================\n"
                         "              MEMORY LAB\n"
                         "========================================\n\n", VGA_CYAN);
    write_text(console, "Memory Management Diagnostics\n\n");
    for (unsigned int i = 0; i < sizeof(lab_commands) / sizeof(lab_commands[0]); i++)
    {
        show_help_entry(console, lab_commands[i].name, lab_commands[i].description);
    }
}

static int run_lab_command(struct console *console, char *line, unsigned int length)
{
    if (length > LINE_CAPACITY)
    {
        write_color(console, "[REJECTED] Lab command is too long.\n", VGA_RED);
        return 1;
    }
    while (*line == ' ')
    {
        line++;
    }
    if (*line == '\0')
    {
        return 0;
    }

    char *argument = line;
    while (*argument != '\0' && *argument != ' ')
    {
        argument++;
    }
    if (*argument == ' ')
    {
        *argument++ = '\0';
        while (*argument == ' ')
        {
            argument++;
        }
    }
    for (unsigned int i = 0; i < sizeof(lab_commands) / sizeof(lab_commands[0]); i++)
    {
        if (text_matches(line, lab_commands[i].name))
        {
            if (lab_commands[i].run != lab_command_write)
            {
                char *end = argument;
                while (*end != '\0')
                {
                    end++;
                }
                while (end > argument && end[-1] == ' ')
                {
                    *--end = '\0';
                }
            }
            lab_commands[i].run(console, argument);
            return 1;
        }
    }
    write_color(console, "Unknown Memory Lab command.\n", VGA_RED);
    return 1;
}

void kernel_main(void)
{
    struct console console = { 0, 0 };
    char line[LINE_CAPACITY + 1];

    clear_screen(&console);
    show_banner(&console);
    next_line(&console);
    while (1)
    {
        show_prompt(&console);
        unsigned int length = read_line(&console, line, memlab_active);
        int separate;
        if (memlab_active)
        {
            separate = run_lab_command(&console, line, length);
        }
        else if (pending_step != STEP_NONE)
        {
            submit_account_input(&console, line);
            separate = pending_step == STEP_NONE;
        }
        else if (editing_file != 0)
        {
            submit_text(&console, line, length);
            separate = editing_file == 0;
        }
        else
        {
            separate = run_command(&console, line, length) && editing_file == 0;
        }
        wipe_text(line, sizeof(line));
        if (separate)
        {
            next_line(&console);
        }
    }
}
