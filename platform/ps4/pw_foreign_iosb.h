/* 07.96: the result of an overlapped operation whose own thread is gone, written by another thread of the process
 * (tools/build-wow64-world-ps4.py puts this in server.c). The layout is the owner's. The memory may have left with the
 * owner's program, so each field goes through the checked write; Information first and Status last, as set_async_iosb. */
static void pw_foreign_iosb( client_ptr_t iosb, BOOL wow, NTSTATUS status, ULONG_PTR info )
{
    static LONG gone;
    ULONG info32 = info;
    NTSTATUS ret;

    if (!iosb) return;
    if (wow)
    {
        IO_STATUS_BLOCK32 *io = wine_server_get_ptr( iosb );
        if (!(ret = virtual_uninterrupted_write_memory( &io->Information, &info32, sizeof(info32) )))
            ret = virtual_uninterrupted_write_memory( &io->Status, &status, sizeof(status) );
    }
    else
    {
        IO_STATUS_BLOCK *io = wine_server_get_ptr( iosb );
        if (!(ret = virtual_uninterrupted_write_memory( &io->Information, &info, sizeof(info) )))
            ret = virtual_uninterrupted_write_memory( &io->Status, &status, sizeof(status) );
    }
    if (ret && InterlockedIncrement( &gone ) <= 16)
        fprintf( stderr, "PWAPC result dropped: iosb=%p wow=%d status=%#x, its program is gone\n",
                 wine_server_get_ptr( iosb ), wow, (unsigned int)status );
}
