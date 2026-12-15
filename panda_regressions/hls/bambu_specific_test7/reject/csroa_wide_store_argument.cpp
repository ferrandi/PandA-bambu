// An 8-byte store at a[2] of a completely partitioned int array reaches a[2] and a[3], which are in two banks: CSROA
// would send it to the bank of a[2] alone and write past its element, so it has to stop.
void top(int a[8], long long v)
{
#pragma HLS ARRAY_PARTITION variable = a complete dim = 1
   *(long long*)&a[2] = v;
}
