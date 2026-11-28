proc build_project {} {
    set project_dir [pwd]
    set project [string map {- _} [file tail $project_dir]]
    set project_file [file join $project_dir "$project.gprj"]
    set f [open $project_file r]
    set xml [read $f]
    close $f

    if {![regexp {<Device\s+name="([^"]+)"\s+pn="([^"]+)"} $xml -> device part]} {
        error "Cannot read device from $project_file"
    }

    set files {}
    foreach tag [regexp -all -inline {<File\s+[^>]*>} $xml] {
        if {![regexp {path="([^"]+)"} $tag -> path] ||
            ![regexp {enable="([01])"} $tag -> enabled]} {
            error "Invalid file entry in $project_file: $tag"
        }
        if {$enabled} {
            if {[string first "&" $path] >= 0} {
                error "XML escapes in project file paths are not supported: $path"
            }
            set path [file normalize [file join $project_dir $path]]
            if {![file isfile $path]} {
                error "Project source does not exist: $path"
            }
            lappend files $path
        }
    }
    if {[llength $files] == 0} {
        error "No enabled source files in $project_file"
    }

    set build_dir [file join $project_dir impl gowin-cli]
    file mkdir $build_dir
    cd $build_dir
    set output [file join impl pnr "$project.bin"]
    file delete -force $output

    set_device -name $device $part
    foreach path $files {
        add_file $path
    }
    # Keep these options in sync with the Gowin GUI project settings.
    set_option -output_base_name $project
    set_option -looplimit 2000
    set_option -use_mspi_as_gpio 1
    set_option -bit_format bin
    set_option -bit_crc_check 1
    set_option -bit_security 1
    set_option -bit_incl_bsram_init 1
    set_option -power_on_reset_monitor 1

    if {$project eq "rescue"} {
        set_option -verilog_std v2001
        set_option -vhdl_std vhd1993
    } else {
        set_option -verilog_std sysv2017
        set_option -use_sspi_as_gpio 1
        set_option -use_ready_as_gpio 1
        set_option -use_done_as_gpio 1
        set_option -use_reconfign_as_gpio 1
        set_option -rw_check_on_ram 1
        if {[string match "ptrs_*" $project]} {
            set_option -vhdl_std vhd2008
            set_option -bit_compress 1
        } else {
            set_option -vhdl_std vhd1993
        }
    }
    run all
    if {![file isfile $output] || [file size $output] == 0} {
        error "Gowin did not produce $output"
    }
}

if {[catch {build_project} message]} {
    puts stderr "Build failed: $message"
    exit 1
}
exit 0
