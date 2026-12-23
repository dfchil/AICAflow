/* Plays the one song from the start, lets it ring out, then exits.
   If the flow never reports DONE, it prints the instance status once a
   second past the song's end and exits 8 s past it anyway. */
static enj_ctrlr_state_t *frame_test_input(void) {
    static enj_ctrlr_state_t pad;
    static bool started;
    static unsigned quiet_frames, late_frames;
    memset(&pad, 0, sizeof(pad));
    if (playing == 0) {
        started = true; quiet_frames = 0;
        if (playback_ms() > duration_ms + 2000u) {
            if (late_frames % 60 == 0) {
                afx_instance_status_t s;
                int st = afx_instance_status(instance, &s);
                printf("SUNRISE LATE ms=%lu st=%d state=%lu result=%lu pos=%lu deadline=%lu now=%lu detail=%lu loops=%lu\n",
                       (unsigned long)playback_ms(), st, (unsigned long)s.state, (unsigned long)s.result,
                       (unsigned long)s.position, (unsigned long)s.next_deadline,
                       (unsigned long)afx_status_timer_ticks(), (unsigned long)s.detail, (unsigned long)s.loops);
            }
            if (++late_frames == 6 * 60) {
                printf("SUNRISE NOT DONE: exiting\n");
                enj_state_flag_shutdown(NULL);
            }
        }
    }
    else if (started && ++quiet_frames == 120) {
        printf("SUNRISE PLAYED: exiting\n");
        enj_state_flag_shutdown(NULL);
    }
    return &pad;
}
