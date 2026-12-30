// the Switch gets % wrong and its / can land one too low
int whole_divide(int value, int by)
{
    int times = value / by;
    int left = value - times * by;
    return left >= by ? times + 1 : (left < 0 ? times - 1 : times);
}

int whole_remainder(int value, int by)
{
    return value - whole_divide(value, by) * by;
}
