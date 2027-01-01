extern "C" __declspec(noinline) unsigned weighted_total(unsigned items, unsigned boxes)
{
    return items * 13u + boxes * 7u + 100u;
}
