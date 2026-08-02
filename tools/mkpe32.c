#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uint16_t e_magic;        
    uint16_t e_cblp;         
    uint16_t e_cp;           
    uint16_t e_crlc;         
    uint16_t e_cparhdr;      
    uint16_t e_minalloc;     
    uint16_t e_maxalloc;     
    uint16_t e_ss;           
    uint16_t e_sp;           
    uint16_t e_csum;         
    uint16_t e_ip;           
    uint16_t e_cs;           
    uint16_t e_lfarlc;       
    uint16_t e_ovno;         
    uint16_t e_res[4];       
    uint16_t e_oemid;        
    uint16_t e_oeminfo;      
    uint16_t e_res2[10];     
    uint32_t e_lfanew;       
} __attribute__((packed)) dos_header;

typedef struct {
    uint32_t signature;      
    uint16_t machine;        
    uint16_t num_sections;   
    uint32_t timestamp;      
    uint32_t symbol_table;   
    uint32_t num_symbols;    
    uint16_t optional_size;  
    uint16_t characteristics;
} __attribute__((packed)) coff_header;

typedef struct {
    uint16_t magic;          
    uint8_t  major_linker;   
    uint8_t  minor_linker;   
    uint32_t code_size;      
    uint32_t init_data;      
    uint32_t uninit_data;    
    uint64_t entry_addr;     
    uint64_t code_base;      
    uint64_t image_base;     
    uint32_t section_align;  
    uint32_t file_align;     
    uint16_t major_os;       
    uint16_t minor_os;       
    uint16_t major_image;    
    uint16_t minor_image;    
    uint16_t major_subsys;   
    uint16_t minor_subsys;   
    uint32_t win32_version;  
    uint32_t image_size;     
    uint32_t header_size;    
    uint32_t checksum;       
    uint16_t subsystem;      
    uint16_t dll_characteristics;
    uint64_t stack_reserve;  
    uint64_t stack_commit;   
    uint64_t heap_reserve;   
    uint64_t heap_commit;    
    uint32_t loader_flags;   
    uint32_t num_rva_sizes;  
    uint32_t export_rva;     
    uint32_t export_size;    
    uint32_t import_rva;     
    uint32_t import_size;    
    uint32_t resource_rva;   
    uint32_t resource_size;  
    uint32_t exception_rva;  
    uint32_t exception_size; 
    uint32_t security_rva;   
    uint32_t security_size;  
    uint32_t fixup_rva;      
    uint32_t fixup_size;     
    uint32_t debug_rva;      
    uint32_t debug_size;     
} __attribute__((packed)) opt_header_pe32plus;

typedef struct {
    uint8_t  name[8];        
    uint32_t virtual_size;   
    uint32_t virtual_addr;   
    uint32_t raw_size;       
    uint32_t raw_addr;       
    uint32_t reloc_addr;     
    uint32_t line_addr;      
    uint16_t num_reloc;      
    uint16_t num_line;       
    uint32_t characteristics;
} __attribute__((packed)) section_header;

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <input.bin> <output.efi> [entry_offset]\n", argv[0]);
        return 1;
    }

    FILE *fin = fopen(argv[1], "rb");
    if (!fin) { perror("input"); return 1; }

    fseek(fin, 0, SEEK_END);
    long fsize = ftell(fin);
    fseek(fin, 0, SEEK_SET);

    uint8_t *code = malloc(fsize);
    fread(code, 1, fsize, fin);
    fclose(fin);

    uint64_t entry_off = (argc >= 4) ? strtoull(argv[3], NULL, 0) : 0;

    uint32_t section_align = 0x1000;
    uint32_t file_align    = 0x200;
    uint32_t image_base    = 0x0;

    uint32_t code_align = (fsize + file_align - 1) & ~(file_align - 1);
    uint32_t code_virtual_size = (fsize + section_align - 1) & ~(section_align - 1);
    uint32_t header_size = sizeof(dos_header) + 4 + sizeof(coff_header) +
                           sizeof(opt_header_pe32plus) + sizeof(section_header);
    header_size = (header_size + file_align - 1) & ~(file_align - 1);

    dos_header dos = {0};
    dos.e_magic  = 0x5A4D;  
    dos.e_lfanew = sizeof(dos_header);

    coff_header coff = {0};
    coff.signature     = 0x00004550;  
    coff.machine       = 0x8664;      
    coff.num_sections  = 1;
    coff.optional_size = sizeof(opt_header_pe32plus);
    coff.characteristics = 0x200E;    

    opt_header_pe32plus opt = {0};
    opt.magic           = 0x020B;    
    opt.major_linker    = 1;
    opt.minor_linker    = 0;
    opt.code_size       = code_align;
    opt.code_base       = 0x1000;
    opt.entry_addr      = opt.code_base + entry_off;
    opt.image_base      = image_base;
    opt.section_align   = section_align;
    opt.file_align      = file_align;
    opt.major_os        = 0;
    opt.minor_os        = 0;
    opt.major_image     = 1;
    opt.minor_image     = 0;
    opt.major_subsys    = 0;
    opt.minor_subsys    = 0;
    opt.header_size     = header_size;
    opt.subsystem       = 0x0A;      
    opt.stack_reserve   = 0x10000;
    opt.stack_commit    = 0x1000;
    opt.heap_reserve    = 0x10000;
    opt.heap_commit     = 0x1000;
    opt.num_rva_sizes   = 16;        
    opt.fixup_rva       = 0x1000;    
    opt.fixup_size      = 0;         
    
    section_header sec = {0};
    memcpy(sec.name, ".text", 6);
    sec.virtual_size   = code_virtual_size;
    sec.virtual_addr   = 0x1000;
    sec.raw_size       = code_align;
    sec.raw_addr       = header_size;
    sec.characteristics = 0x60000020; 

    uint32_t last_sec_end = sec.virtual_addr + ((code_virtual_size > code_align) ? code_virtual_size : code_align);
    uint32_t image_size_calc = last_sec_end;
    if (image_size_calc < header_size) image_size_calc = header_size;
    image_size_calc = (image_size_calc + section_align - 1) & ~(section_align - 1);
    opt.image_size      = image_size_calc;

    FILE *fout = fopen(argv[2], "wb");
    if (!fout) { perror("output"); return 1; }

    fwrite(&dos, sizeof(dos), 1, fout);
    fwrite(&coff, sizeof(coff), 1, fout);
    fwrite(&opt, sizeof(opt), 1, fout);
    fwrite(&sec, sizeof(sec), 1, fout);

    long pos = ftell(fout);
    if (pos < header_size) {
        static const uint8_t pad[0x200] = {0};
        fwrite(pad, 1, header_size - pos, fout);
    }

    fwrite(code, 1, fsize, fout);

    if (fsize < code_align) {
        static const uint8_t pad[0x200] = {0};
        fwrite(pad, 1, code_align - fsize, fout);
    }

    fclose(fout);

    printf("PE32+ created: %s\n", argv[2]);
    printf("  Code size: %ld bytes (padded to %u)\n", fsize, code_align);
    printf("  Entry offset: 0x%llX\n", (unsigned long long)entry_off);
    printf("  Image size: %u bytes\n", opt.image_size);
    printf("  Subsystem: UEFI application (0x0A)\n");

    free(code);
    return 0;
}
