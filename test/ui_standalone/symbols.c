// Which functions the linker put into a program: part of `zig build test`.
//
//     symbols <program> +beginning_of_a_function_it_has -beginning_of_functions_it_must_not_have ...
//
// Reads the symbol table of an ELF file of this computer's byte order, 32 or 64 bits.

#include <elf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char* data;
static size_t size;

static const void* at(size_t offset, size_t length) {
    if (offset <= size && length <= size - offset) return data + offset;
    printf("symbols: this isn't a whole ELF file\n");
    exit(1);
}

typedef struct SECTION {
    unsigned type, link;
    size_t offset, size;
} SECTION;

static SECTION section_get(unsigned i) {
    if (data[EI_CLASS] == ELFCLASS64) {
        const Elf64_Ehdr* h = at(0, sizeof(*h));
        const Elf64_Shdr* s = at(h->e_shoff + (size_t)i * sizeof(*s), sizeof(*s));
        return (SECTION){s->sh_type, s->sh_link, s->sh_offset, s->sh_size};
    }
    const Elf32_Ehdr* h = at(0, sizeof(*h));
    const Elf32_Shdr* s = at(h->e_shoff + (size_t)i * sizeof(*s), sizeof(*s));
    return (SECTION){s->sh_type, s->sh_link, s->sh_offset, s->sh_size};
}

int main(int argument_count, char** arguments) {
    FILE* file = argument_count > 2 ? fopen(arguments[1], "rb") : 0;
    if (!file) return 2;
    fseek(file, 0, SEEK_END);
    size = (size_t)ftell(file);
    rewind(file);
    data = malloc(size + 1);
    if (!data || fread(data, 1, size, file) != size || size < sizeof(Elf32_Ehdr) || memcmp(data, ELFMAG, SELFMAG)) return 2;
    fclose(file);
    const int is_64 = data[EI_CLASS] == ELFCLASS64;
    const unsigned section_count = is_64 ? ((const Elf64_Ehdr*)at(0, sizeof(Elf64_Ehdr)))->e_shnum : ((const Elf32_Ehdr*)data)->e_shnum;

    int found[64] = {0}, failed = 0;
    unsigned symbol_count = 0;
    for (unsigned i = 0; i < section_count; ++i) {
        const SECTION symbols = section_get(i);
        if (symbols.type != SHT_SYMTAB && symbols.type != SHT_DYNSYM) continue;
        const SECTION names = section_get(symbols.link);
        const size_t entry = is_64 ? sizeof(Elf64_Sym) : sizeof(Elf32_Sym);
        for (size_t s = 0; s < symbols.size / entry; ++s) {
            const void* symbol = at(symbols.offset + s * entry, entry);
            size_t offset = is_64 ? ((const Elf64_Sym*)symbol)->st_name : ((const Elf32_Sym*)symbol)->st_name;
            if (offset >= names.size) continue;
            const char* name = at(names.offset + offset, names.size - offset);
            symbol_count++;
            for (int a = 2; a < argument_count && a < 64; ++a) {
                const char* wanted = arguments[a] + 1;
                if (strncmp(name, wanted, strlen(wanted)) || found[a]++) continue;
                if (arguments[a][0] == '-') {
                    printf("symbols: %s contains %s\n", arguments[1], name);
                    failed = 1;
                }
            }
        }
    }
    for (int a = 2; a < argument_count && a < 64; ++a) {
        if (arguments[a][0] != '+' || found[a]) continue;
        printf("symbols: %s doesn't contain %s, of %u symbols\n", arguments[1], arguments[a] + 1, symbol_count);
        failed = 1;
    }
    return failed;
}
